using System.Globalization;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Text;

namespace Azure.ScriptCompiler;

// This is the existing ProjectScripts compilation contract. Only the active
// runtime framework and the trusted Azure.Engine binding are references.
internal sealed class ProjectCompiler
{
    private const string Defaults = """
        global using System;
        global using System.Collections.Generic;
        global using System.IO;
        global using System.Linq;
        global using System.Net.Http;
        global using System.Threading;
        global using System.Threading.Tasks;
        """;
    private static readonly CSharpParseOptions ParseOptions =
        new(LanguageVersion.CSharp13, preprocessorSymbols: ["TRACE", "NET", "NET9_0", "NET9_0_OR_GREATER"]);
    // The asset database accepts a namespace-qualified ASCII .azscript type.
    private static readonly Regex ManifestType = new(@"^[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)+$",
        RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
    private static readonly Lazy<MetadataReference[]> Framework = new(() =>
    {
        var root = Path.GetDirectoryName(typeof(object).Assembly.Location);
        var assemblies = (string?)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES")
            ?? throw new InvalidOperationException("Missing CoreCLR platform assemblies");
        return assemblies.Split(Path.PathSeparator)
            .Where(path => string.Equals(Path.GetDirectoryName(path), root, StringComparison.OrdinalIgnoreCase))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .Select(path => MetadataReference.CreateFromFile(path)).ToArray();
    });

    private readonly Dictionary<string, SyntaxTree> trees = new(StringComparer.Ordinal);
    private CSharpCompilation compilation;

    internal ProjectCompiler(string engine)
    {
        var options = new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary,
            optimizationLevel: OptimizationLevel.Release, deterministic: true, allowUnsafe: true,
            nullableContextOptions: NullableContextOptions.Enable, generalDiagnosticOption: ReportDiagnostic.Error);
        var binding = MetadataReference.CreateFromImage(File.ReadAllBytes(engine), filePath: engine);
        compilation = CSharpCompilation.Create("ProjectScripts",
            [CSharpSyntaxTree.ParseText(Defaults, ParseOptions, "ImplicitUsings.g.cs")],
            Framework.Value.Append(binding), options);
    }

    private int Synchronize(Dictionary<string, ScriptSources.Input> inputs)
    {
        foreach (var removed in trees.Keys.Except(inputs.Keys).ToArray())
        {
            compilation = compilation.RemoveSyntaxTrees(trees[removed]);
            trees.Remove(removed);
        }
        var parsed = 0;
        foreach (var (path, input) in inputs.OrderBy(item => item.Key, StringComparer.Ordinal))
        {
            var text = SourceText.From(input.Text, Encoding.UTF8);
            if (trees.TryGetValue(path, out var old))
            {
                if (old.GetText().ContentEquals(text)) continue;
                var updated = old.WithChangedText(text);
                compilation = compilation.ReplaceSyntaxTree(old, updated);
                trees[path] = updated;
            }
            else
            {
                var added = CSharpSyntaxTree.ParseText(text, ParseOptions, path);
                compilation = compilation.AddSyntaxTrees(added);
                trees.Add(path, added);
            }
            ++parsed;
        }
        return parsed;
    }

    private static JsonObject Issue(string code, Location location, string message)
    {
        var span = location.GetLineSpan();
        return new JsonObject
        {
            ["code"] = code, ["path"] = span.Path ?? "", ["line"] = span.StartLinePosition.Line + 1,
            ["column"] = span.StartLinePosition.Character + 1,
            ["message"] = message.Length <= 1024 ? message : message[..1024]
        };
    }

    private List<ScriptType> Discover(JsonArray errors)
    {
        var behaviour = compilation.GetTypeByMetadataName("Azure.Engine.ScriptBehaviour")
            ?? throw new InvalidDataException("Azure.Engine has no ScriptBehaviour contract");
        var seen = new HashSet<ISymbol>(SymbolEqualityComparer.Default);
        var result = new List<ScriptType>();
        foreach (var tree in trees.Values)
        {
            var model = compilation.GetSemanticModel(tree);
            foreach (var declaration in tree.GetRoot().DescendantNodes().OfType<ClassDeclarationSyntax>())
            {
                var type = model.GetDeclaredSymbol(declaration);
                if (type == null || type.IsAbstract || !seen.Add(type)) continue;
                var parent = type.BaseType;
                while (parent != null && !SymbolEqualityComparer.Default.Equals(parent, behaviour))
                    parent = parent.BaseType;
                if (parent == null) continue;
                if (type.DeclaredAccessibility != Accessibility.Public || type.IsGenericType ||
                    type.ContainingType != null || !type.InstanceConstructors.Any(ctor =>
                        ctor.DeclaredAccessibility == Accessibility.Public && ctor.Parameters.Length == 0))
                {
                    errors.Add(Issue("AZCS001", declaration.Identifier.GetLocation(),
                        "A behaviour needs a public non-generic top-level type and public parameterless constructor"));
                    if (errors.Count >= 64) return result;
                    continue;
                }
                var qualified = type.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat)
                    ["global::".Length..].Replace("@", "");
                if (!ManifestType.IsMatch(qualified))
                {
                    errors.Add(Issue("AZCS004", declaration.Identifier.GetLocation(),
                        "A behaviour manifest needs a namespace and ASCII identifiers, for example ProjectScripts.Live"));
                    if (errors.Count >= 64) return result;
                    continue;
                }
                result.Add(new ScriptType(tree.FilePath, type.Name, qualified));
            }
        }
        return result;
    }

    internal ScriptOutput? Emit(ScriptSources sources, JsonArray errors, out int parsed)
    {
        parsed = Synchronize(sources.Files);
        using var stream = new MemoryStream();
        var result = compilation.Emit(stream);
        foreach (var error in result.Diagnostics.Where(d => d.Severity == DiagnosticSeverity.Error).Take(64))
            errors.Add(Issue(error.Id, error.Location, error.GetMessage(CultureInfo.InvariantCulture)));
        if (!result.Success) return null;
        if (stream.Length > 16 * 1024 * 1024) throw new InvalidDataException("ProjectScripts.dll exceeds 16 MiB");
        var types = Discover(errors);
        return errors.Count == 0 ? new ScriptOutput(stream.ToArray(), types) : null;
    }
}

internal sealed record ScriptType(string File, string Name, string QualifiedName);
internal sealed record ScriptOutput(byte[] Assembly, List<ScriptType> Types);

using System.Reflection;
using System.Text;
using System.Text.Json.Nodes;

namespace Azure.ScriptCompiler;

// No source or existing manifest is ever rewritten. Publish new manifests
// first, then atomically replace the sole shared assembly as the commit point.
internal sealed class ScriptPublication
{
    internal const string Reference = "assets:/compiled/ProjectScripts.dll";
    private readonly string root;
    private readonly string assets;
    private readonly string output;
    private Action? rollback;

    internal ScriptPublication(string root, string mount)
    {
        this.root = root;
        assets = Path.GetFullPath(mount);
        if (!Inside(root, assets)) throw new InvalidDataException("Development builds need a local assets mount");
        output = Path.Combine(assets, "compiled", "ProjectScripts.dll");
        CheckPath(root, assets);
    }

    private static bool Inside(string root, string path)
    {
        var relative = Path.GetRelativePath(root, path);
        return !Path.IsPathRooted(relative) && relative != ".." &&
            !relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal);
    }

    private static void CheckPath(string root, string path)
    {
        if (!Inside(root, path)) throw new IOException("Output is outside the project: " + path);
        var directory = root;
        foreach (var part in Path.GetRelativePath(root, path).Split(Path.DirectorySeparatorChar))
        {
            directory = Path.Combine(directory, part);
            if ((Directory.Exists(directory) || File.Exists(directory)) &&
                File.GetAttributes(directory).HasFlag(FileAttributes.ReparsePoint))
                throw new IOException("Linked script output: " + directory);
        }
    }

    private Dictionary<string, byte[]> Plan(ScriptOutput result)
    {
        var manifests = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var type in result.Types)
        {
            var parent = Inside(assets, type.File) ? Path.GetDirectoryName(type.File)!
                : Path.Combine(assets, "compiled", "behaviours");
            var path = Path.Combine(parent, type.Name + ".azscript");
            CheckPath(assets, path);
            var document = new JsonObject
            {
                ["schemaVersion"] = 1, ["type"] = type.QualifiedName, ["assembly"] = Reference
            };
            if (File.Exists(path))
            {
                if (new FileInfo(path).Length > 1024 * 1024 ||
                    !JsonNode.DeepEquals(document, JsonNode.Parse(File.ReadAllText(path))))
                    throw new IOException("Existing manifest belongs to a different script: " + path);
                continue;
            }
            if (!manifests.TryAdd(path, Encoding.UTF8.GetBytes(document.ToJsonString() + "\n")))
                throw new IOException("Two behaviours need the same manifest: " + path);
        }
        return manifests;
    }

    private static void Install(string path, byte[] bytes, bool replace)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = Path.Combine(Path.GetDirectoryName(path)!, ".azbuild-" + Guid.NewGuid().ToString("N"));
        try
        {
            using (var file = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                file.Write(bytes);
            File.Move(temporary, path, replace);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }

    internal void Finish(bool accepted)
    {
        var pending = rollback;
        rollback = null;
        if (!accepted) pending?.Invoke();
    }

    internal int Publish(ScriptOutput result)
    {
        if (rollback != null) throw new InvalidOperationException("Pending asset index update");
        CheckPath(root, output);
        var replace = File.Exists(output);
        if (replace && AssemblyName.GetAssemblyName(output).Name != "ProjectScripts")
            throw new IOException("Refusing to overwrite an unrelated assembly: " + output);
        var manifests = Plan(result);
        var created = new List<string>(manifests.Count);
        // Only a new manifest needs indexing. Keep the previous DLL until
        // the owner validates the new asset snapshot.
        if (replace && new FileInfo(output).Length > 16 * 1024 * 1024)
            throw new IOException("Existing assembly exceeds the script size limit: " + output);
        var original = replace && manifests.Count != 0 ? File.ReadAllBytes(output) : null;
        void RemoveNewManifests()
        {
            foreach (var path in created)
            {
                CheckPath(root, path);
                if (File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(manifests[path]))
                    File.Delete(path);
            }
        }
        try
        {
            foreach (var (path, bytes) in manifests)
            {
                Install(path, bytes, false);
                created.Add(path);
            }
            Install(output, result.Assembly, replace);
            if (created.Count != 0) rollback = () =>
            {
                CheckPath(root, output);
                if (!File.ReadAllBytes(output).AsSpan().SequenceEqual(result.Assembly))
                    throw new IOException("Assembly changed during asset publication: " + output);
                if (original == null) File.Delete(output);
                else Install(output, original, true);
                RemoveNewManifests();
            };
            return created.Count;
        }
        catch
        {
            RemoveNewManifests();
            throw;
        }
    }
}

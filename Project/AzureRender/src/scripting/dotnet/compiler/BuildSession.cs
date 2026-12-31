using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Azure.ScriptCompiler;

internal sealed class BuildSession
{
    private readonly string engine;
    private readonly ScriptPublication publication;
    private readonly ScriptSources sources;
    private ProjectCompiler? compiler;
    private ScriptOutput? candidate;
    private ulong staged;

    internal BuildSession(JsonElement config)
    {
        var root = Path.GetFullPath(config.GetProperty("root").GetString()!);
        engine = config.GetProperty("engine").GetString()!;
        publication = new ScriptPublication(root, config.GetProperty("assets").GetString()!);
        sources = new ScriptSources(root);
    }

    private JsonObject Summary() => new()
    {
        ["revision"] = sources.Revision, ["count"] = sources.Files.Count
    };

    internal JsonObject Scan()
    {
        sources.Scan();
        if (staged != sources.Revision) candidate = null;
        return Summary();
    }

    internal JsonObject Compile(ulong revision)
    {
        candidate = null;
        var started = Stopwatch.StartNew();
        sources.Scan(true);
        if (sources.Revision != revision) return Summary();
        compiler ??= new ProjectCompiler(engine);
        var errors = new JsonArray();
        var result = compiler.Emit(sources, errors, out var parsed);
        sources.Scan(true);
        if (sources.Revision != revision) return Summary();
        var response = Summary();
        response["parsed"] = parsed;
        response["milliseconds"] = started.Elapsed.TotalMilliseconds;
        response["errors"] = errors;
        if (result == null && errors.Count == 0) throw new InvalidDataException("Roslyn emitted no assembly");
        staged = revision;
        candidate = result;
        return response;
    }

    internal JsonObject Finish(bool accepted)
    {
        publication.Finish(accepted);
        return new JsonObject();
    }

    internal JsonObject Publish(ulong revision)
    {
        if (candidate == null || staged != revision || sources.Revision != revision || !sources.Current())
        {
            candidate = null;
            return new JsonObject { ["stale"] = true };
        }
        try
        {
            var created = publication.Publish(candidate);
            return new JsonObject
            {
                ["stale"] = false, ["created"] = created, ["behaviours"] = candidate.Types.Count,
                ["bytes"] = candidate.Assembly.Length, ["assembly"] = ScriptPublication.Reference
            };
        }
        finally { candidate = null; }
    }
}

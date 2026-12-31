using System.Collections.Concurrent;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace Azure.ScriptCompiler;

// Same byte ownership and calling convention as the runtime module. The
// compiler has no script callbacks and never loads a project assembly.
public static class Entry
{
    private static readonly ConcurrentDictionary<ulong, BuildSession> Sessions = new();

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static unsafe int Invoke(void* _, byte* input, uint size, byte* output, uint capacity, uint* written)
    {
        if (input == null || output == null || written == null || size > 1024 * 1024) return 1;
        *written = 0;
        try
        {
            using var document = JsonDocument.Parse(new ReadOnlySpan<byte>(input, (int)size).ToArray());
            var result = Request(document.RootElement);
            return Write(new JsonObject { ["ok"] = true, ["value"] = result }, output, capacity, written);
        }
        catch (Exception error)
        {
            try
            {
                return Write(new JsonObject { ["ok"] = false, ["error"] = error.Message }, output, capacity, written);
            }
            catch { return 1; }
        }
    }

    private static unsafe int Write(JsonObject value, byte* output, uint capacity, uint* written)
    {
        var bytes = Encoding.UTF8.GetBytes(value.ToJsonString());
        if (bytes.Length > capacity) throw new InvalidDataException("Compiler response exceeds host limit");
        bytes.CopyTo(new Span<byte>(output, (int)capacity));
        *written = (uint)bytes.Length;
        return 0;
    }

    private static JsonObject Request(JsonElement request)
    {
        var op = request.GetProperty("operation").GetString();
        if (op == "diagnostics") return new JsonObject { ["sessions"] = Sessions.Count };
        var id = request.GetProperty("session").GetUInt64();
        if (op == "close")
        {
            if (Sessions.TryRemove(id, out var closing)) closing.Finish(false);
            return new JsonObject();
        }
        var session = Sessions.GetOrAdd(id, _ => new BuildSession(request));
        lock (session)
        {
            return op switch
            {
                "scan" => session.Scan(),
                "compile" => session.Compile(request.GetProperty("revision").GetUInt64()),
                "publish" => session.Publish(request.GetProperty("revision").GetUInt64()),
                "accept" => session.Finish(true),
                "rollback" => session.Finish(false),
                _ => throw new ArgumentException("Unknown compiler request")
            };
        }
    }
}

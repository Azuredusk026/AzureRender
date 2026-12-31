using System.Text;

namespace Azure.ScriptCompiler;

internal sealed class ScriptSources(string root)
{
    private const int MiB = 1024 * 1024;
    private static readonly UTF8Encoding Utf8 = new(false, true);
    private static readonly HashSet<string> Excluded = new(StringComparer.OrdinalIgnoreCase)
    {
        "obj", "bin", "build", "dist", "node_modules", "Library", "Temp", "packages"
    };

    internal sealed record Input(long Size, DateTime Modified, string Text);
    internal Dictionary<string, Input> Files { get; private set; } = new(StringComparer.Ordinal);
    internal ulong Revision { get; private set; }
    private long fullScan;

    private IEnumerable<FileInfo> Enumerate()
    {
        var stack = new Stack<DirectoryInfo>();
        stack.Push(new DirectoryInfo(root));
        while (stack.TryPop(out var directory))
        {
            foreach (var entry in directory.EnumerateFileSystemInfos())
            {
                if (entry.Name.StartsWith('.') || entry.Attributes.HasFlag(FileAttributes.ReparsePoint)) continue;
                if (entry is DirectoryInfo child)
                {
                    if (!Excluded.Contains(child.Name)) stack.Push(child);
                }
                else if (entry is FileInfo file && file.Extension.Equals(".cs", StringComparison.OrdinalIgnoreCase))
                    yield return file;
            }
        }
    }

    internal void Scan(bool force = false)
    {
        var next = new Dictionary<string, Input>(StringComparer.Ordinal);
        long remaining = 64 * MiB;
        var changed = false;
        var now = Environment.TickCount64;
        var readAll = force || now >= fullScan;
        foreach (var file in Enumerate())
        {
            if (next.Count >= 4096 || file.Length > 4 * MiB || (remaining -= file.Length) < 0)
                throw new InvalidDataException("C# input exceeds the development build budget: " + file.FullName);
            Files.TryGetValue(file.FullName, out var old);
            if (!readAll && old != null && old.Size == file.Length && old.Modified == file.LastWriteTimeUtc)
            {
                next.Add(file.FullName, old);
                continue;
            }
            using var input = new FileStream(file.FullName, FileMode.Open, FileAccess.Read,
                                              FileShare.ReadWrite | FileShare.Delete);
            if (input.Length != file.Length) throw new IOException("Save in progress: " + file.FullName);
            var bytes = new byte[(int)file.Length];
            input.ReadExactly(bytes);
            var offset = bytes.AsSpan().StartsWith(Encoding.UTF8.Preamble) ? 3 : 0;
            var text = Utf8.GetString(bytes, offset, bytes.Length - offset);
            changed |= old?.Text != text;
            next.Add(file.FullName, new Input(file.Length, file.LastWriteTimeUtc, text));
        }
        if (changed || next.Count != Files.Count || Revision == 0) ++Revision;
        Files = next;
        if (readAll) fullScan = now + 1000;
    }

    // Publication is on the owner thread. Full content comparison happens on
    // the compiler worker immediately beforehand.
    internal bool Current()
    {
        var count = 0;
        foreach (var file in Enumerate())
        {
            if (!Files.TryGetValue(file.FullName, out var input) ||
                input.Size != file.Length || input.Modified != file.LastWriteTimeUtc) return false;
            ++count;
        }
        return count == Files.Count;
    }
}

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

[assembly: AssemblyTitle("AzureRender NPR Study")]
[assembly: AssemblyProduct("AzureRender")]
[assembly: AssemblyDescription("Vulkan rendering workbench for Windows x64")]
[assembly: AssemblyVersion("1.0.0.0")]

internal static class StudyLauncher
{
    static readonly Assembly Self = Assembly.GetExecutingAssembly();
    [DllImport("user32.dll")]
    static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")]
    static extern IntPtr GetForegroundWindow();
    static string Hex(byte[] bytes)
    {
        return BitConverter.ToString(bytes).Replace("-", "").ToLowerInvariant();
    }

    // Only paths listed by the packager may be created. Never overwrite a user file.
    static string Child(string root, string relative)
    {
        string path = root;
        foreach (string part in relative.Split('/'))
        {
            if (part.Length == 0 || part == "." || part == ".." ||
                part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || part.EndsWith("."))
                throw new InvalidDataException("Invalid package entry.");
            path = Path.Combine(path, part);
            if ((File.Exists(path) || Directory.Exists(path)) &&
                (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException("Unexpected link in application directory: " + path);
        }
        return path;
    }

    static void Validate(string root, string[] lines, ZipArchive source, IProgress<int> progress)
    {
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        using (var sha = SHA256.Create())
        {
            for (int i = 0; i < lines.Length; i++)
            {
                var row = lines[i].Split('\t');
                if (row.Length != 2 || !names.Add(row[1]))
                    throw new InvalidDataException("Invalid package inventory.");
                string file = Child(root, row[1]);
                if (source != null)
                {
                    var entry = source.GetEntry(row[1]);
                    if (entry == null) throw new InvalidDataException("Missing resource: " + row[1]);
                    Directory.CreateDirectory(Path.GetDirectoryName(file));
                    using (var input = entry.Open())
                    using (var output = new FileStream(file, FileMode.CreateNew, FileAccess.Write))
                        input.CopyTo(output);
                }
                using (var fileStream = File.OpenRead(file))
                    if (Hex(sha.ComputeHash(fileStream)) != row[0])
                        throw new InvalidDataException("Resource changed: " + file +
                            "\nMove the affected installation folder aside and open the original EXE again.");
                if (i % 10 == 0) progress.Report((i + 1) * 100 / lines.Length);
            }
        }
    }

    static string Prepare(IProgress<int> progress)
    {
        using (Stream index = Self.GetManifestResourceStream("Study.index"))
        {
            if (index == null) return AppDomain.CurrentDomain.BaseDirectory;
            string version;
            using (var sha = SHA256.Create()) version = Hex(sha.ComputeHash(index)).Substring(0, 20);
            index.Position = 0;
            string[] lines;
            using (var reader = new StreamReader(index, Encoding.UTF8))
                lines = reader.ReadToEnd().Split(new[] {'\n'}, StringSplitOptions.RemoveEmptyEntries);
            string home = Environment.GetEnvironmentVariable("LOCALAPPDATA");
            if (String.IsNullOrEmpty(home) || !Path.IsPathRooted(home))
                throw new IOException("A writable Windows user profile is required.");
            string parent = Child(home, "AzureRender/Study");
            string target = Child(parent, version);
            foreach (string line in lines)
                if (Path.Combine(target, line.Substring(line.IndexOf('\t') + 1)).Length >= 260)
                    throw new PathTooLongException("Your Windows profile path is too long for the study files. " +
                        "Use a shorter local account path.");
            if (Directory.Exists(target))
            {
                Validate(target, lines, null, progress);
                return target;
            }
            // A temporary name must fit whenever the final version directory fits.
            string stage = Child(parent, "tmp-" + Guid.NewGuid().ToString("N").Substring(0, 16));
            if (Directory.Exists(stage)) throw new IOException("Temporary directory already exists.");
            Directory.CreateDirectory(stage);
            try
            {
                using (var stream = Self.GetManifestResourceStream("Study.zip"))
                using (var archive = new ZipArchive(stream, ZipArchiveMode.Read))
                    Validate(stage, lines, archive, progress);
                Directory.Move(stage, target);
            }
            finally
            {
                if (Directory.Exists(stage)) Directory.Delete(stage, true);
            }
            return target;
        }
    }

    static Process StartEditor(string root, bool workbench, bool smoke, out string log, out long offset)
    {
        string project = Child(root, "project/project.azureproject");
        string exe = Child(root, "bin/AzureRender.exe");
        string share = Child(root, "share/AzureRender");
        string config = Child(root, "project/.azure/" + (workbench ? "workbench-editor" : "defense-editor"));
        if (!File.Exists(project) || !File.Exists(exe) || !Directory.Exists(share))
            throw new FileNotFoundException("Missing application files. Keep bin, project and share together.");
        if (!File.Exists(Path.Combine(Environment.SystemDirectory, "vulkan-1.dll")))
            throw new FileNotFoundException("Vulkan is missing. Install the graphics driver from your GPU vendor.");
        Directory.CreateDirectory(config);
        log = Path.Combine(config, "logs", "azurerender.log.jsonl");
        offset = LogLength(log);
        var area = Screen.PrimaryScreen.WorkingArea;
        double dpi;
        using (var screen = Graphics.FromHwnd(IntPtr.Zero)) dpi = screen.DpiX / 96.0;
        int units = Math.Min(100, (int)Math.Min((area.Width - 24 * dpi) / 16, (area.Height - 48 * dpi) / 9));
        if (units < 1) throw new IOException("No usable monitor found.");
        string options = "--editor-project \"" + project +
            "\" --width " + units * 16 + " --height " + units * 9 +
            " --set editor.scale=0.82 --set editor.language=1 --gpu-timing";
        if (smoke) options += " --smoke-frames 40 --runtime-report \"" + Path.Combine(config, "smoke.json") + "\"";
        var info = new ProcessStartInfo(exe, options) {
            WorkingDirectory = root, UseShellExecute = false, CreateNoWindow = true
        };
        var env = info.EnvironmentVariables;
        env["AZURERENDER_RESOURCE_ROOT"] = share;
        env["AZURERENDER_EDITOR_CONFIG"] = config;
        env.Remove("AZURERENDER_EDITOR_WORKSPACE");
        if (workbench) env["AZURERENDER_EDITOR_WORKSPACE"] = "workbench";
        env.Remove("AZURERENDER_EDITOR_DPI");
        env.Remove("AZURERENDER_EDITOR_UI_ACTIONS");
        env.Remove("AZURERENDER_UI_OBSERVATION");
        env.Remove("VK_INSTANCE_LAYERS");
        env.Remove("VK_LAYER_SETTINGS_PATH");
        env["VK_LOADER_LAYERS_DISABLE"] = "~implicit~";
        env["AZURERENDER_PIPELINE_CHECKPOINTS"] = "1";
        env["AZURERENDER_PARALLEL_SCENE_PREPARATION"] = "1";
        env["AZURERENDER_PARALLEL_MATERIAL_PIPELINES"] = "1";
        return Process.Start(info);
    }

    // Read only new diagnostics. Log access is optional and must never prevent startup.
    static long LogLength(string path)
    {
        try { return new FileInfo(path).Length; }
        catch (IOException) { return 0; }
        catch (UnauthorizedAccessException) { return 0; }
    }

    static int StartupStage(string path, ref long offset, int stage)
    {
        try
        {
            using (var input = new FileStream(path, FileMode.Open, FileAccess.Read,
                       FileShare.ReadWrite | FileShare.Delete))
            {
                if (input.Length < offset) offset = 0;
                if (input.Length == offset) return stage;
                input.Position = Math.Max(offset, input.Length - 65536);
                using (var reader = new StreamReader(input, Encoding.UTF8))
                {
                    string next = reader.ReadToEnd();
                    offset = input.Position;
                    if (next.Contains("Completed editor interface") || next.Contains("Completed developer views"))
                        return 4;
                    if (next.Contains("Scene load phase createGraphicsPipeline complete")) return 3;
                    if (next.Contains("Scene load phase createGraphicsPipeline begin")) return 2;
                    if (next.Contains("Starting scene renderer")) return 1;
                }
            }
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
        return stage;
    }

    static async Task WatchStartup(Process child, Form form, Label status, string log, long offset)
    {
        var timer = Stopwatch.StartNew();
        string[] labels = { "Starting Vulkan", "Loading the character", "Preparing graphics pipelines",
                            "Opening the editor" };
        int stage = 0;
        bool raised = false;
        while (!child.HasExited)
        {
            await Task.Delay(350);
            child.Refresh();
            if (child.HasExited) break;
            stage = StartupStage(log, ref offset, stage);
            if (stage == labels.Length) break;
            var elapsed = timer.Elapsed;
            status.Text = String.Format("{0}    {1}:{2:00}", labels[stage], (int)elapsed.TotalMinutes, elapsed.Seconds);
            IntPtr editor = child.MainWindowHandle;
            if (editor == IntPtr.Zero) continue;
            if (!raised && GetForegroundWindow() == editor)
            {
                form.Activate();
                raised = true;
            }
            // If diagnostics are unavailable, let the editor own the display.
            if ((stage == 0 && elapsed.TotalSeconds > 20) || elapsed.TotalMinutes > 10) break;
        }
    }

    [STAThread]
    static int Main(string[] args)
    {
        bool workbench = String.Equals(Path.GetFileName(Self.Location), "OpenWorkbench.exe",
            StringComparison.OrdinalIgnoreCase) || Array.IndexOf(args, "--workbench") >= 0;
        bool smoke = Array.IndexOf(args, "--smoke") >= 0;
        SetProcessDPIAware();
        Application.EnableVisualStyles();
        bool owner;
        using (var guard = new Mutex(true, @"Local\AzureRender-NPR-Study-Launcher", out owner))
        {
            if (!owner)
            {
                if (!smoke) MessageBox.Show("AzureRender is already starting or running.", "AzureRender");
                return 2;
            }
            int result = 1;
            using (var form = new Form {
                Text = "AzureRender", StartPosition = FormStartPosition.CenterScreen, ControlBox = false,
                ClientSize = new Size(460, 169), FormBorderStyle = FormBorderStyle.FixedDialog,
                BackColor = Color.FromArgb(24, 29, 39), ForeColor = Color.White,
                AutoScaleMode = AutoScaleMode.Dpi, AutoScaleDimensions = new SizeF(96, 96)
            })
            {
                var title = new Label { Text = "AzureRender    /    NPR Study", AutoSize = true,
                    Font = new Font("Segoe UI", 15, FontStyle.Bold), Left = 22, Top = 18 };
                var status = new Label { Text = "Preparing and checking project resources...", AutoSize = true,
                    Font = new Font("Segoe UI", 10), Left = 24, Top = 66 };
                var hint = new Label { Text = "The first launch can take several minutes.", AutoSize = true,
                    Font = new Font("Segoe UI", 9), ForeColor = Color.LightSteelBlue, Left = 24, Top = 96 };
                var bar = new ProgressBar { Left = 26, Top = 135, Width = 406, Height = 8 };
                form.Controls.AddRange(new Control[] {title, status, hint, bar});
                form.Shown += async delegate {
                    try
                    {
                        var progress = new Progress<int>(v => bar.Value = v);
                        string root = await Task.Run(() => Prepare(progress));
                        bar.Style = ProgressBarStyle.Marquee;
                        status.Text = "Starting Vulkan...";
                        string log;
                        long offset;
                        using (Process child = StartEditor(root, workbench, smoke, out log, out offset))
                        {
                            await WatchStartup(child, form, status, log, offset);
                            form.Hide();
                            await Task.Run(() => child.WaitForExit());
                            result = child.ExitCode;
                            if (result != 0) throw new IOException("AzureRender exited with code " + result +
                                ". Check your graphics driver and the logs under\n" + Path.Combine(root, "project", ".azure"));
                        }
                    }
                    catch (Exception e)
                    {
                        if (!smoke) MessageBox.Show(e.Message, "AzureRender", MessageBoxButtons.OK, MessageBoxIcon.Error);
                        else Console.Error.WriteLine(e);
                    }
                    finally { form.Close(); }
                };
                Application.Run(form);
            }
            return result;
        }
    }
}

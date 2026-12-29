using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;

public static class TimerHumanoidSampler
{
    [Serializable] public sealed class RigNode
    {
        public int fileId, parent;
        public string name;
        public Vector3 position, scale;
        public Quaternion rotation;
    }

    [Serializable] public sealed class Rig
    {
        public int animatorNode, maxFramesPerChunk;
        public string avatar;
        public string[] clips, clipLabels, sourceClipNames;
        public RigNode[] nodes;
    }

    [Serializable] public sealed class ClipResult
    {
        public string name, sourceName;
        public float length, rate;
        public bool human;
        public List<Frame> frames = new List<Frame>();
    }

    [Serializable] public sealed class Frame
    {
        public double time;
        public Vector3[] positions, scales;
        public Quaternion[] rotations;
    }

    [Serializable] public sealed class Result
    {
        public string version;
        public string[] controlBones;
        public ClipResult[] clips;
    }

    [Serializable] public sealed class SampleChunk
    {
        public string file, sha256;
        public int frames;
        public string[] clips, clipLabels, sourceClipNames;
        public long bytes, managedBytes;
        public double encodeMilliseconds;
    }

    [Serializable] public sealed class SampleIndex
    {
        public int schemaVersion = 1, frameLimit;
        public string version;
        public List<SampleChunk> chunks = new List<SampleChunk>();
    }

    public static void Run()
    {
        string project = Path.GetDirectoryName(Application.dataPath);
        string batch = Environment.GetEnvironmentVariable("AZURE_NPR_MOTION_BATCH");
        Rig input = JsonUtility.FromJson<Rig>(File.ReadAllText(Path.Combine(project, "timer-voice-rig-" + batch + ".json")));
        Transform[] transforms = new Transform[input.nodes.Length];
        for (int i = 0; i < input.nodes.Length; ++i)
        {
            RigNode node = input.nodes[i];
            Transform target = new GameObject(node.name).transform;
            if (node.parent >= 0)
                target.SetParent(transforms[node.parent], false);
            transforms[i] = target;
        }
        Restore(input, transforms);
        Animator animator = transforms[input.animatorNode].gameObject.AddComponent<Animator>();
        animator.avatar = AssetDatabase.LoadAssetAtPath<Avatar>("Assets/" + input.avatar);
        if (!animator.avatar || !animator.avatar.isHuman || !animator.avatar.isValid)
            throw new InvalidOperationException("Recovery Avatar failed Humanoid import");
        animator.applyRootMotion = false;
        animator.fireEvents = false;
        animator.cullingMode = AnimatorCullingMode.AlwaysAnimate;
        int limit = input.maxFramesPerChunk;
        if (limit < 0)
            throw new InvalidOperationException("Expected a nonnegative sample frame limit");
        animator.Rebind();
        string[] bones = Array.ConvertAll(new[] { HumanBodyBones.Hips, HumanBodyBones.Head, HumanBodyBones.LeftHand,
                                                  HumanBodyBones.RightFoot }, bone => animator.GetBoneTransform(bone).name);
        var index = new SampleIndex { version = Application.unityVersion, frameLimit = limit };
        var pending = new List<ClipResult>();
        int frames = 0;
        string outputStem = "timer-voice-samples-" + batch;
        bool labeled = (input.clipLabels?.Length ?? 0) > 0;
        if (labeled && (input.clipLabels.Length != input.clips.Length ||
                        input.sourceClipNames?.Length != input.clips.Length))
            throw new InvalidOperationException("Expected one sample label and source name for each clip");
        for (int i = 0; i < input.clips.Length; ++i)
        {
            string source = input.clips[i];
            AnimationClip clip = AssetDatabase.LoadAssetAtPath<AnimationClip>("Assets/" + source);
            if (!clip || !clip.humanMotion || clip.length <= 0 || clip.frameRate <= 0)
                throw new InvalidOperationException("Recovery clip failed Humanoid import: " + source);
            string label = labeled ? input.clipLabels[i] : clip.name;
            if (labeled && (string.IsNullOrEmpty(label) ||
                            (clip.name != input.sourceClipNames[i] && clip.name != Path.GetFileNameWithoutExtension(source))))
                throw new InvalidOperationException("Imported clip does not match the source label: " + source);
            int intervals = (int)Math.Ceiling(clip.length * (double)clip.frameRate - 1e-4);
            if (limit > 0)
            {
                if (intervals + 1 > limit)
                    throw new InvalidOperationException("Source clip exceeds the chunk frame limit: " + source);
                if (frames + intervals + 1 > limit)
                {
                    WriteChunk(project, outputStem, bones, pending, frames, index);
                    frames = 0;
                }
            }
            pending.Add(Sample(input, transforms, animator, clip, label, intervals));
            frames += intervals + 1;
        }
        if (limit == 0)
        {
            WriteSamples(Path.Combine(project, outputStem + ".json.gz"), bones, pending);
            return;
        }
        WriteChunk(project, outputStem, bones, pending, frames, index);
        using (var target = new FileStream(Path.Combine(project, outputStem + ".chunks.json"), FileMode.CreateNew))
        using (var writer = new StreamWriter(target, new System.Text.UTF8Encoding(false)))
            writer.Write(JsonUtility.ToJson(index, false));
    }

    private static ClipResult Sample(Rig input, Transform[] transforms, Animator animator, AnimationClip clip, string label, int intervals)
    {
        Restore(input, transforms);
        animator.Rebind();
        PlayableGraph graph = PlayableGraph.Create("Recovery original poses");
        try
        {
            graph.SetTimeUpdateMode(DirectorUpdateMode.Manual);
            AnimationClipPlayable playable = AnimationClipPlayable.Create(graph, clip);
            playable.SetApplyFootIK(false);
            playable.SetApplyPlayableIK(false);
            AnimationPlayableOutput.Create(graph, clip.name, animator).SetSourcePlayable(playable);
            graph.Play();
            var result = new ClipResult { name = label, sourceName = clip.name, length = clip.length, rate = clip.frameRate, human = clip.humanMotion };
            var sampling = System.Diagnostics.Stopwatch.StartNew();
            for (int key = 0; key <= intervals; ++key)
            {
                double sampleTime = key == intervals ? clip.length : key / (double)clip.frameRate;
                var frame = new Frame { time = sampleTime, positions = new Vector3[transforms.Length],
                                       rotations = new Quaternion[transforms.Length], scales = new Vector3[transforms.Length] };
                playable.SetTime(frame.time);
                graph.Evaluate(0);
                for (int j = 0; j < transforms.Length; ++j)
                {
                    frame.positions[j] = transforms[j].localPosition;
                    frame.rotations[j] = transforms[j].localRotation;
                    frame.scales[j] = transforms[j].localScale;
                }
                result.frames.Add(frame);
            }
            sampling.Stop();
            Debug.Log(string.Format(System.Globalization.CultureInfo.InvariantCulture,
                "Azure Humanoid sample: {0} frames={1} elapsedMs={2:F3}",
                result.name, result.frames.Count, sampling.Elapsed.TotalMilliseconds));
            return result;
        }
        finally
        {
            graph.Destroy();
        }
    }

    private static void WriteChunk(string project, string stem, string[] bones, List<ClipResult> clips,
                                   int frames, SampleIndex index)
    {
        if (clips.Count == 0)
            throw new InvalidOperationException("Expected sampled clips in each chunk");
        string file = stem + "-" + index.chunks.Count.ToString("D4", System.Globalization.CultureInfo.InvariantCulture) + ".json.gz";
        string path = Path.Combine(project, file);
        var encoding = System.Diagnostics.Stopwatch.StartNew();
        WriteSamples(path, bones, clips);
        encoding.Stop();
        string sha256;
        using (var input = File.OpenRead(path))
        using (var sha = System.Security.Cryptography.SHA256.Create())
            sha256 = BitConverter.ToString(sha.ComputeHash(input)).Replace("-", "").ToLowerInvariant();
        index.chunks.Add(new SampleChunk { file = file, frames = frames, sha256 = sha256,
            clips = clips.ConvertAll(clip => clip.name).ToArray(), bytes = new FileInfo(path).Length,
            encodeMilliseconds = encoding.Elapsed.TotalMilliseconds, managedBytes = GC.GetTotalMemory(false) });
        clips.Clear();
    }

    private static void WriteSamples(string path, string[] bones, List<ClipResult> clips)
    {
        using (var target = new FileStream(path, FileMode.CreateNew))
        using (var compressed = new System.IO.Compression.GZipStream(target, System.IO.Compression.CompressionLevel.Optimal))
        using (var output = new StreamWriter(compressed, new System.Text.UTF8Encoding(false)))
            output.Write(JsonUtility.ToJson(new Result { version = Application.unityVersion, controlBones = bones,
                                                         clips = clips.ToArray() }, false));
    }

    private static void Restore(Rig rig, Transform[] transforms)
    {
        for (int i = 0; i < transforms.Length; ++i)
        {
            transforms[i].localPosition = rig.nodes[i].position;
            transforms[i].localRotation = rig.nodes[i].rotation;
            transforms[i].localScale = rig.nodes[i].scale;
        }
    }
}

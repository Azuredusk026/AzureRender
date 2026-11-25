using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;

public static class PenguinLayerProbe {
    [Serializable] public class Input { public int row, body, face; public bool speaking; public float gaze, dt; }
    [Serializable] public class Schedule { public Input[] frames; public float elapsedBefore; }
    [Serializable] public class Frame {
        public int frame, row, body, nextBody, face, talk;
        public float bodyPhase, blend;
        public float[] weights, baseWeights;
        public Quaternion[] joints, baseJoints;
        public Vector3 baseHips, hips;
    }
    [Serializable] public class Output {
        public string editor;
        public string[] joints, targets;
        public Frame[] frames;
    }
    [Serializable] public class HipSample { public float look; public Quaternion rotation; public Vector3 translation; }
    [Serializable] public class HipCalibration { public string editor, controller, avatar; public HipSample[] samples; }

    private static string Digest(string path) {
        using (var file = File.OpenRead(path))
        using (var sha = System.Security.Cryptography.SHA256.Create())
            return BitConverter.ToString(sha.ComputeHash(file)).Replace("-", "").ToLowerInvariant();
    }
    public static void Calibrate() {
        var dir = Path.GetDirectoryName(Application.dataPath);
        var rig = JsonUtility.FromJson<StoryBodyControllerProbe.Rig>(File.ReadAllText(Path.Combine(dir,"story-body-probe.json")));
        var config = JsonUtility.FromJson<StoryFaceControllerProbe.Settings>(File.ReadAllText(Path.Combine(dir,"story-face-probe.json")));
        var controller = AssetDatabase.LoadAssetAtPath<AnimatorController>(rig.controller);
        var baseline = StoryFaceControllerProbe.Create(rig,config,controller,0,0,0,0);
        var observed = StoryFaceControllerProbe.Create(rig,config,controller,0,0,1,0);
        int hip = Array.FindIndex(rig.nodes, node => node.name == "Character_Hips");
        if (hip < 0) throw new InvalidOperationException("Missing Avatar hips");
        var result = new HipCalibration {editor=Application.unityVersion,controller=Digest(Path.Combine(dir,rig.controller)),
            avatar=Digest(Path.Combine(dir,"Assets/CharacterAvatar.asset")),samples=new HipSample[61]};
        try {
            baseline.graph.Evaluate(0);
            observed.graph.Evaluate(0);
            for (int i=0;i<result.samples.Length;i++) {
                float scale = (float)i / (result.samples.Length-1);
                observed.controller.SetFloat("LookScale",scale);
                observed.graph.Evaluate(0);
                var source = baseline.nodes[hip];
                var target = observed.nodes[hip];
                result.samples[i]=new HipSample {look=scale,rotation=Quaternion.Inverse(source.localRotation)*target.localRotation,
                    translation=target.localPosition-source.localPosition};
            }
            File.WriteAllText(Path.Combine(dir,"penguin-gaze-hips.json"),JsonUtility.ToJson(result));
        } finally {
            foreach (var instance in new [] {observed,baseline}) {
                instance.graph.Destroy();
                UnityEngine.Object.DestroyImmediate(instance.face.sharedMesh);
                UnityEngine.Object.DestroyImmediate(instance.root);
            }
        }
    }
    public static void Run() {
        var dir = Path.GetDirectoryName(Application.dataPath);
        var rig = JsonUtility.FromJson<StoryBodyControllerProbe.Rig>(File.ReadAllText(Path.Combine(dir,"story-body-probe.json")));
        var config = JsonUtility.FromJson<StoryFaceControllerProbe.Settings>(File.ReadAllText(Path.Combine(dir,"story-face-probe.json")));
        var schedule = JsonUtility.FromJson<Schedule>(File.ReadAllText(Path.Combine(dir,"penguin-schedule.json")));
        var controller = AssetDatabase.LoadAssetAtPath<AnimatorController>(rig.controller);
        var actor = StoryFaceControllerProbe.Create(rig, config, controller, 1, 1, 1, .5f);
        var baseline = StoryFaceControllerProbe.Create(rig, config, controller, 0, 0, 0, 0);
        var joints = new [] {"Character_Hips","Character_LeftUpLeg","Character_Spine1","Character_Neck","Character_Head","Character_LeftArm","Character_RightArm","Character_LeftShoulder","Character_RightShoulder","Character_Spine","Character_Spine2"};
        var indices = joints.Select(name => Array.FindIndex(rig.nodes,n => n.name == name)).ToArray();
        if (indices.Any(i => i < 0)) throw new InvalidOperationException("Missing source rig joint");
        var result = new Output { editor=Application.unityVersion, joints=joints, targets=config.names, frames=new Frame[schedule.frames.Length] };
        try {
            var animator = actor.controller;
            actor.graph.Evaluate(0);
            baseline.graph.Evaluate(0);
            if (schedule.elapsedBefore > 0) {
                actor.graph.Evaluate(schedule.elapsedBefore);
                baseline.graph.Evaluate(schedule.elapsedBefore);
            }
            for (int i=0; i<schedule.frames.Length; ++i) {
                var input=schedule.frames[i];
                animator.SetInteger("MotionType",input.body);
                animator.SetInteger("Facial",input.face);
                animator.SetBool("Enable_Talk",input.speaking);
                animator.SetFloat("LookScale",input.gaze);
                baseline.controller.SetInteger("MotionType",input.body);
                baseline.graph.Evaluate(input.dt);
                actor.graph.Evaluate(input.dt);
                var body=animator.GetCurrentAnimatorStateInfo(0);
                result.frames[i]=new Frame {frame=i,row=input.row,body=body.shortNameHash,
                    nextBody=animator.GetNextAnimatorStateInfo(0).shortNameHash, bodyPhase=body.normalizedTime,
                    blend=animator.GetAnimatorTransitionInfo(0).normalizedTime,
                    face=animator.GetCurrentAnimatorStateInfo(2).shortNameHash,talk=animator.GetCurrentAnimatorStateInfo(3).shortNameHash,
                    baseWeights=Enumerable.Range(0,config.names.Length).Select(n => baseline.face.GetBlendShapeWeight(n)).ToArray(),
                    weights=Enumerable.Range(0,config.names.Length).Select(n => actor.face.GetBlendShapeWeight(n)).ToArray(),
                    hips=actor.nodes[indices[0]].localPosition,baseHips=baseline.nodes[indices[0]].localPosition,
                    baseJoints=indices.Select(n => baseline.nodes[n].localRotation).ToArray(),
                    joints=indices.Select(n => actor.nodes[n].localRotation).ToArray()};
            }
            StoryFaceControllerProbe.SaveGzip(Path.Combine(dir,"penguin-source.json.gz"),JsonUtility.ToJson(result));
            StoryFaceControllerProbe.RunBodyClips();
            Calibrate();
        } finally {
            foreach (var instance in new [] {actor, baseline}) {
                instance.graph.Destroy();
                UnityEngine.Object.DestroyImmediate(instance.root);
            }
        }
    }
}

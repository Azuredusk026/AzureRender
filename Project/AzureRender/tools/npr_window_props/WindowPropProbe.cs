using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.Animations;
using UnityEngine;
using UnityEngine.Animations;
using UnityEngine.Playables;

public static class WindowPropProbe {
    [Serializable] public class Pose {
        public Vector3 sash, chair;
        public Quaternion chairRotation;
    }
    [Serializable] public class Motion {
        public string name;
        public float chairEvent, sashEvent, seconds;
        public Pose[] samples;
        public Pose tidy;
    }
    [Serializable] public class Report {
        public string editor;
        public int fps;
        public Pose idle;
        public Motion[] motions;
    }

    private sealed class Prop : IDisposable {
        public readonly GameObject root;
        public readonly Transform part;
        public readonly PlayableGraph graph;
        public readonly AnimatorControllerPlayable controller;

        public Prop(string asset, string child) {
            root=new GameObject(asset);
            part=new GameObject(child).transform;
            part.SetParent(root.transform,false);
            var animator=root.AddComponent<Animator>();
            animator.cullingMode=AnimatorCullingMode.AlwaysAnimate;
            var graphValue=PlayableGraph.Create(asset);
            graphValue.SetTimeUpdateMode(DirectorUpdateMode.Manual);
            graph=graphValue;
            controller=AnimatorControllerPlayable.Create(graph,AssetDatabase.LoadAssetAtPath<AnimatorController>("Assets/AnimatorController/"+asset+".controller"));
            AnimationPlayableOutput.Create(graph,asset,animator).SetSourcePlayable(controller);
            graph.Play();
            graph.Evaluate(0);
        }
        public void Dispose() { graph.Destroy(); UnityEngine.Object.DestroyImmediate(root); }
    }

    private static Pose Read(Prop sash, Prop chair) {
        return new Pose {sash=sash.part.localPosition,chair=chair.part.localPosition,chairRotation=chair.part.localRotation};
    }

    private static Motion Sample(Prop sash, Prop chair, bool open) {
        var verb=open?"OpenWindow":"CloseWindow";
        var file=open?"anim_wild_window_0":"anim_wild_window_close_0";
        var clip=AssetDatabase.LoadAssetAtPath<AnimationClip>("Assets/AnimationClip/"+file+".anim");
        var events=AnimationUtility.GetAnimationEvents(clip);
        float seat=events.Single(e=>e.functionName=="PlayChairAnimation"+verb).time;
        float glass=events.Single(e=>e.functionName=="PlayWindowAnimation"+verb).time;
        var triggers=new [] { (time:seat,prop:chair), (time:glass,prop:sash) }.OrderBy(x=>x.time).ToArray();
        var poses=new List<Pose> {Read(sash,chair)};
        int next=0;
        float previous=0;
        for (int i=1;i<=600;i++) {
            float now=i/60f;
            while (next<triggers.Length && triggers[next].time<=now) {
                float t=triggers[next].time;
                sash.graph.Evaluate(t-previous);
                chair.graph.Evaluate(t-previous);
                triggers[next].prop.controller.SetTrigger("Play"+verb);
                previous=t;
                next++;
            }
            sash.graph.Evaluate(now-previous);
            chair.graph.Evaluate(now-previous);
            previous=now;
            poses.Add(Read(sash,chair));
        }
        if (!sash.controller.GetCurrentAnimatorStateInfo(0).IsName(verb) || !chair.controller.GetCurrentAnimatorStateInfo(0).IsName(verb))
            throw new InvalidOperationException("Source prop controller did not enter "+verb);
        // ImmediateTidyingAnimation plays the current sash endpoint and Chair_Idle.
        sash.controller.Play(Animator.StringToHash(verb),0,1);
        chair.controller.Play(Animator.StringToHash("Chair_Idle"),0,0);
        sash.graph.Evaluate(0);
        chair.graph.Evaluate(0);
        return new Motion {name=verb,chairEvent=seat,sashEvent=glass,seconds=clip.length,samples=poses.ToArray(),tidy=Read(sash,chair)};
    }

    public static void Run() {
        using (var sash=new Prop("WindowAnimationCtr","m_window_part"))
        using (var chair=new Prop("ChairAnimationCtr","m_Chair")) {
            sash.controller.SetTrigger("ResetWindow");
            for (int i=0;i<20;i++) { sash.graph.Evaluate(1f/60); chair.graph.Evaluate(1f/60); }
            var result=new Report {editor=Application.unityVersion,fps=60,idle=Read(sash,chair)};
            result.motions=new [] { Sample(sash,chair,true),Sample(sash,chair,false),Sample(sash,chair,true) };
            File.WriteAllText(Path.Combine(Application.dataPath,"../window-props.json"),JsonUtility.ToJson(result));
        }
    }
}

import tempfile
import unittest
from pathlib import Path
from struct import pack

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.room_body_retime import retime_animation
from tools.npr_room.room_eye_binding import bind_room_eyes
from tools.npr_room.skinned_mesh_export import add_accessor
from tools.npr_room.verify_timer_motion import accessor


class RoomEyeAndClockTests(unittest.TestCase):
    def test_constant_rate_changes_only_clip_timestamps(self):
        doc={"accessors":[],"bufferViews":[],"animations":[]}
        binary=bytearray()
        key=add_accessor(doc,binary,pack("<3f",0,.3,.6),3,"SCALAR",5126)
        sample=add_accessor(doc,binary,pack("<3f",3,2,1),3,"SCALAR",5126)
        source={"name":"original","samplers":[{"input":key,"output":sample,"interpolation":"LINEAR"}],
                "channels":[{"sampler":0,"target":{"node":0,"path":"weights"}}]}
        doc["animations"].append(source)
        pose_bytes=bytes(binary)
        i=retime_animation(doc,binary,0,"half",.5)
        result=doc["animations"][i]
        self.assertEqual(bytes(binary[:len(pose_bytes)]),pose_bytes)
        self.assertEqual(result["samplers"][0]["output"],sample)
        self.assertEqual(result["channels"],source["channels"])
        actual=[row[0] for row in accessor(doc,binary,result["samplers"][0]["input"],1)]
        for left,right in zip(actual,(0,.6,1.2),strict=True):
            self.assertAlmostEqual(left,right,places=6)

    def test_independent_eye_weights_leave_control_triangle_at_rest(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            face = root / "face.glb"
            rig = root / "rig.glb"
            result = root / "result.glb"
            doc={"asset":{"version":"2.0"},"buffers":[{}],"accessors":[],"bufferViews":[],"nodes":[
                {"name":"Character_Head","children":[1]},{"name":"Face","mesh":0,"skin":0}
            ],"scenes":[{"nodes":[0]}],"scene":0}
            binary=bytearray()
            vertices=[(-1,0,0),(-.9,0,0),(-.9,.1,0),(1,0,0),(.9,0,0),(.9,.1,0),
                      (0,1,0),(.1,1,0),(.1,1.1,0)]
            p=add_accessor(doc,binary,pack("<27f",*(x for v in vertices for x in v)),9,"VEC3",5126,34962)
            indices=add_accessor(doc,binary,bytes(range(9)),9,"SCALAR",5121,34963)
            joints=add_accessor(doc,binary,bytes(36),9,"VEC4",5121,34962)
            weights=add_accessor(doc,binary,pack("<36f",*([1,0,0,0]*9)),9,"VEC4",5126,34962)
            inverse=add_accessor(doc,binary,pack("<16f",*([1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1])),
                                 1,"MAT4",5126)
            offsets=pack("<27f",*([.01,0,0]*6+[0,0,0]*3))
            gaze=add_accessor(doc,binary,offsets,9,"VEC3",5126,34962)
            names=["blendShape1.Eye_look_"+direction for direction in ("left","right","up","down")]
            doc["meshes"]=[{"extras":{"targetNames":names},"weights":[0]*4,"primitives":[{
                "indices":indices,"attributes":{"POSITION":p,"JOINTS_0":joints,"WEIGHTS_0":weights},
                "targets":[{"POSITION":gaze} for _ in names]
            }]}]
            doc["skins"]=[{"joints":[0],"inverseBindMatrices":inverse}]
            doc["buffers"][0]["byteLength"]=len(binary)
            write_glb(face,doc,bytes(binary))
            write_glb(rig,{"asset":{"version":"2.0"},"nodes":[
                {"name":"Character_Head","children":[1,3]},
                {"name":"Character_LeftEye","translation":[-1,0,0],"children":[2]},{"name":"Character_LeftEye2"},
                {"name":"Character_RightEye","translation":[1,0,0],"children":[4]},{"name":"Character_RightEye2"}
            ]},b"")
            proof=bind_room_eyes(face,rig,result)
            output,raw=parse_glb(result)
            self.assertEqual(proof["eyes"]["Character_LeftEye"]["vertices"],[0,1,2])
            self.assertEqual(proof["eyes"]["Character_RightEye"]["vertices"],[3,4,5])
            self.assertEqual(proof["controls"],[6,7,8])
            self.assertEqual(proof["neutralErrorMetres"],0)
            self.assertEqual(output["meshes"],doc["meshes"])
            joint_view=output["bufferViews"][output["accessors"][joints]["bufferView"]]
            start=joint_view["byteOffset"]
            self.assertEqual(list(raw[start:start+36:4]),[1,1,1,2,2,2,0,0,0])

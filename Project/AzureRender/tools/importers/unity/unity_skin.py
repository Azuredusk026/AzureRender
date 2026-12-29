"""Build one glTF joint palette from the renderer-local Unity bone tables."""
import numpy as np

from unity_source import local


class Palette:
    def __init__(self, model, indices):
        self.model = model
        self.indices = indices
        self.joints, self.matrices = [], []
        self.entries = {}
        self.used = set()

    def _bind_probe_anchor(self, renderer, mesh_index):
        anchor = local(renderer.data.get("m_ProbeAnchor"))
        if anchor == "0" or anchor not in self.indices or int(renderer.data.get("m_LightProbeUsage", 1)) != 1:
            return
        # Slot copies belong to the renderer. The shared material document stays independent of the rig.
        data = self.model.data
        for primitive in data["meshes"][mesh_index]["primitives"]:
            if "material" not in primitive:
                continue
            extras = data["materials"][primitive["material"]].get("extras", {})
            if "stylizedToon" in extras.get("azureRenderMaterial", {}) and "azureLightmap" not in extras:
                node = self.indices[anchor]
                if extras.setdefault("azureProbeAnchor", node) != node:
                    raise ValueError("Different probe anchors require separate renderer material slots")

    def joint(self, key, row):
        if key not in self.indices:
            raise ValueError("Skin bone lies outside its rig: " + key)
        node = self.indices[key]
        source = np.array([[float(row[f"e{r}{c}"]) for c in range(4)] for r in range(4)])
        flip = np.diag([1, 1, -1, 1])
        matrix = (flip @ source @ flip).T.ravel().astype("<f4")
        identity = node, matrix.tobytes()
        if identity in self.entries:
            return self.entries[identity]
        if node in self.used:
            # Two mesh spaces can have different inverse binds for one bone.
            # glTF requires unique joint indices. An identity child inherits its exact pose.
            nodes = self.model.data["nodes"]
            nodes[node].setdefault("children", []).append(len(nodes))
            node = len(nodes)
            nodes.append({"name": f"BindSpace_{node}"})
        self.used.add(node)
        self.entries[identity] = len(self.joints)
        self.joints.append(node)
        self.matrices.append(matrix)
        return self.entries[identity]

    def attach(self, renderer_key, renderer, mesh_obj, mesh_index, shape_names, visible=True, *, separate=False):
        data = self.model.data
        index = self.indices[renderer_key]
        node = data["nodes"][index]
        if "mesh" in node:
            raise ValueError("Ambiguous animation renderer on transform " + renderer_key)
        if separate and node.get("children"):
            # Renderer.enabled affects the surface, never its child transforms.
            index = len(data["nodes"])
            node["children"].append(index)
            node = {"name": f"Surface_{index}"}
            data["nodes"].append(node)
        if not visible:
            extensions = data.setdefault("extensionsUsed", [])
            if "AZURE_node_opacity" not in extensions:
                extensions.append("AZURE_node_opacity")
            node.setdefault("extensions", {})["AZURE_node_opacity"] = {"schemaVersion": 1, "opacity": 0}
        node["mesh"] = mesh_index
        self._bind_probe_anchor(renderer, mesh_index)
        weights = renderer.data.get("m_BlendShapeWeights", [])
        if weights and shape_names:
            if len(weights) != len(shape_names):
                raise ValueError("Blend shape count mismatches renderer")
            node["weights"] = [float(w)*.01 for w in weights]
        bones = [local(ref) for ref in renderer.data.get("m_Bones", [])]
        if not bones:
            return index
        matrices = mesh_obj.data.get("m_BindPose", [])
        if len(matrices) != len(bones):
            raise ValueError("Bind pose and bone count differ")
        remap = np.asarray([self.joint(k, mat) for k, mat in zip(bones, matrices)])
        if remap.max() > 65535:
            raise ValueError("Skin exceeds the glTF joint index range")
        visited = set()
        for primitive in data["meshes"][mesh_index]["primitives"]:
            attrs = primitive["attributes"]
            if "JOINTS_0" not in attrs or "WEIGHTS_0" not in attrs:
                raise ValueError("Skinned renderer requires joint indices and weights")
            accessor = attrs["JOINTS_0"]
            if accessor in visited:
                continue
            visited.add(accessor)
            view = data["bufferViews"][data["accessors"][accessor]["bufferView"]]
            joints = np.frombuffer(self.model.buffer, "<u2", count=view["byteLength"]//2, offset=view["byteOffset"])
            if joints.max() >= len(remap):
                raise ValueError("Joint index exceeds the renderer bone count")
            joints[:] = remap[joints]
        node["skin"] = 0
        return index

    def finish(self):
        if self.joints:
            self.model.data["skins"] = [{"joints": self.joints,
                                         "inverseBindMatrices": self.model.accessor(self.matrices, "MAT4")}]

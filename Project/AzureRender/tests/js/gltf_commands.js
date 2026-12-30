// Exercise the published files and the CLI package without opening a private project.
const assert = require("node:assert/strict");
const {execFileSync} = require("node:child_process");
const {createHash} = require("node:crypto");
const fs = require("node:fs");
const os = require("node:os");
const path = require("node:path");

const digest = (file) => createHash("sha256").update(fs.readFileSync(file)).digest("hex");
const align = (size) => Math.ceil(size / 4) * 4;

function triangle() {
    const accessors = [], bufferViews = [], parts = [];
    let length = 0;
    function append(values, type, componentType) {
        const bytes = Buffer.from(values.buffer);
        const index = bufferViews.length;
        bufferViews.push({buffer: 0, byteOffset: length, byteLength: bytes.length});
        accessors.push({bufferView: index, componentType, type, count: 3});
        parts.push(bytes, Buffer.alloc(align(bytes.length) - bytes.length));
        length += align(bytes.length);
        return index;
    }
    const attributes = {
        POSITION: append(new Float32Array([0,0,0, 1,0,0, 0,1,0]), "VEC3", 5126),
        TEXCOORD_0: append(new Float32Array([0,0, 1,0, 0,1]), "VEC2", 5126),
        JOINTS_0: append(new Uint8Array(12), "VEC4", 5121),
        WEIGHTS_0: append(new Float32Array([1,0,0,0, 1,0,0,0, 1,0,0,0]), "VEC4", 5126)
    };
    Object.assign(accessors[0], {min: [0,0,0], max: [1,1,0]});
    const indices = append(new Uint16Array([0,1,2]), "SCALAR", 5123);
    const scene = {
        asset: {version: "2.0"}, scene: 0, scenes: [{nodes: [0,2]}],
        nodes: [{name: "Bip001_Spine2", children: [1]}, {name: "Bip001_Head"}, {mesh: 0, skin: 0}],
        skins: [{joints: [1], skeleton: 0}], materials: [{name: "Brow"}],
        meshes: [{primitives: [{attributes, indices, material: 0}]}],
        buffers: [{byteLength: length}], bufferViews, accessors
    };
    const text = JSON.stringify(scene);
    const json = Buffer.from(text.padEnd(align(text.length)));
    const header = Buffer.alloc(20);
    header.write("glTF");
    header.writeUInt32LE(2, 4);
    header.writeUInt32LE(28 + json.length + length, 8);
    header.writeUInt32LE(json.length, 12);
    header.write("JSON", 16);
    const bin = Buffer.alloc(8);
    bin.writeUInt32LE(length);
    bin.write("BIN", 4);
    return Buffer.concat([header, json, bin, ...parts]);
}

function document(file) {
    const data = fs.readFileSync(file);
    assert.equal(data.readUInt32LE(8), data.length);
    return JSON.parse(data.toString("utf8", 20, 20 + data.readUInt32LE(12)));
}

function verify(root, pixel) {
    const tools = path.join(root, "tools");
    const canonical = path.join(tools, "cli/assets");
    const source = path.resolve(__dirname, "../../tools");
    const assets = path.join(root, "assets_private/laevat_static");
    const input = path.join(assets, "probe.glb");
    for (const directory of [canonical, path.join(assets, "textures"), path.join(root, "assets_public")])
        fs.mkdirSync(directory, {recursive: true});
    for (const name of ["audit_brow_mesh", "bc5_normal_png", "inject_gltf_textures", "inject_gltf_idle_animation"]) {
        for (const file of [name + ".js", "cli/assets/" + name + ".js"])
            fs.copyFileSync(path.join(source, file), path.join(tools, file));
    }
    fs.writeFileSync(input, triangle());
    fs.writeFileSync(path.join(root, "assets_public/face_sdf_v1.png"), pixel);
    fs.writeFileSync(path.join(assets, "textures/Probe.png"), pixel);
    fs.writeFileSync(path.join(assets, "unreal_material_textures.json"),
        JSON.stringify({material_textures: {Brow: {BaseTex: "/Game/Matcap/Probe.Probe"}}}));
    const outputs = [];
    for (const dir of [tools, canonical]) {
        const run = (name, ...args) => execFileSync(process.execPath, [path.join(dir, name + ".js"), ...args],
            {cwd: assets, encoding: "utf8", timeout: 10000});
        const material = path.join(dir, "textured mesh.glb");
        const animated = path.join(dir, "idle mesh.glb");
        run("inject_gltf_textures", input, material);
        const receipt = JSON.parse(fs.readFileSync(material + ".provenance.json", "utf8"));
        assert.equal(receipt.generator.sha256, digest(path.join(canonical, "inject_gltf_textures.js")));
        assert.equal(receipt.dependencies.codec.sha256, digest(path.join(canonical, "bc5_normal_png.js")));
        assert.equal(receipt.source.sha256, digest(input));
        assert.equal(receipt.output.sha256, digest(material));
        assert.equal(document(material).materials[0].pbrMetallicRoughness.baseColorTexture.index, 0);
        run("inject_gltf_idle_animation", material, animated);
        const channels = document(animated).animations[0].channels;
        assert.deepEqual(channels.map(c => c.target.node), [0, 1]);
        const [finding] = JSON.parse(run("audit_brow_mesh", animated));
        assert.equal(finding.topology.triangles, 1);
        assert.equal(finding.topology.boundaryEdges, 3);
        assert.equal(finding.skinning.invalidWeightSums, 0);
        outputs.push([digest(material), digest(animated)]);
    }
    assert.deepEqual(outputs[0], outputs[1]);
}

module.exports = function verifyGltfCommands(pixel) {
    const parent = fs.realpathSync(os.tmpdir());
    const root = fs.mkdtempSync(path.join(parent, "Azure glTF "));
    try {
        verify(root, pixel);
    } finally {
        assert.equal(path.dirname(fs.realpathSync(root)), parent);
        fs.rmSync(root, {recursive: true});
    }
};

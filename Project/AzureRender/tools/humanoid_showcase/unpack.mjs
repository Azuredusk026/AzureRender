// Expand EXT_meshopt_compression into the GLB fallback buffer.
import {readFileSync, writeFileSync} from 'node:fs';
import {pathToFileURL} from 'node:url';
import {resolve} from 'node:path';
const {MeshoptDecoder} = await import(pathToFileURL(resolve(process.argv[2])));
await MeshoptDecoder.ready;
for (const file of process.argv.slice(3)) {
    const bytes = readFileSync(file);
    const end = 20 + bytes.readUInt32LE(12);
    const doc = JSON.parse(bytes.subarray(20, end));
    const data = bytes.subarray(end + 8);
    const buffer = Buffer.alloc(doc.buffers[1].byteLength);
    for (const view of doc.bufferViews) {
        const chunk = view.extensions?.EXT_meshopt_compression;
        if (!chunk) continue;
        const {count, byteStride, byteOffset, byteLength, mode, filter} = chunk;
        MeshoptDecoder.decodeGltfBuffer(buffer.subarray(view.byteOffset, view.byteOffset + view.byteLength),
            count, byteStride, data.subarray(byteOffset, byteOffset + byteLength), mode, filter);
    }
    writeFileSync(file + '.bin', buffer);
}

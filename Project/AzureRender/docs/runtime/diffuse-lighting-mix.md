# 普通材质的受光比例

资产工具 `convert_material_semantics.mix_diffuse_lighting(material, unlit_fraction)`
接受普通非金属 glTF 材质和零至一的比例，返回独立材质对象。
工具将指定比例的基色分配到空闲的自发光通道，保留底图绑定的纹理坐标、
基色透明度和粗糙度。零比例返回原参数的副本。
这一近似适用于单独测量部分受光的底色。
[角色同帧对照](../acceptance/nr/evidence/2026-11-25/room-character-lighting/README.md)记录两种天气的材质适用范围。

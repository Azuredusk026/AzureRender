from pathlib import Path

from tools.npr_room.join_room_application import assign, compact_face
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.test_pomodoro_runtime import run


def verify_face_assembly(world, library, output):
    world_story = (world / "assets/pomodoro.lua").read_text(encoding="utf-8")
    original = assign(world_story, "story_face_tracks")
    declarations, compact = compact_face(original)
    assets = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
    probe = Path(__file__).resolve().with_name("joined_face_probe.lua")
    program = output / "face-equivalence.lua"
    receipt = output / "face-equivalence.tsv"
    program.write_text(
        declarations + "local original = " + original + "\nlocal compact = " + compact + "\n"
        + (assets / "story-face.lua").read_text(encoding="utf-8") + "\n"
        + probe.read_text(encoding="utf-8") + "\n"
        + "local result = assert(io.open(" + lua_value(receipt.as_posix()) + ", 'w'))\n"
        + "isolatedFaces(original, compact, result)\nassert(result:close())\n",
        encoding="utf-8", newline="\n",
    )
    run(library, [program])
    exact_values, ordered_indices, compared_frames = map(int, receipt.read_text(encoding="utf-8").split())
    assert exact_values > 10000 and ordered_indices > 10000 and compared_frames == 60
    return dict(exactValues=exact_values, orderedIndices=ordered_indices, isolatedFrames=compared_frames)

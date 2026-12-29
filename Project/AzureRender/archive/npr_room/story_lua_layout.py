"""Encode story command records using constructors shared by field layout."""

from tools.npr_room.story_chapters import lua_value


def encode_story_chapters(chapters):
    layouts = {}
    definitions = []
    encoded_chapters = []
    for chapter in chapters:
        commands = []
        for row in chapter["commands"]:
            fields = tuple(row)
            if fields not in layouts:
                name = layouts[fields] = f"r{len(layouts) + 1}"
                parameters = [f"a{index}" for index in range(1, len(fields) + 1)]
                record = ",".join(f"[{lua_value(key)}]={parameter}"
                                  for key, parameter in zip(fields, parameters, strict=True))
                definitions.append(f"local function {name}({','.join(parameters)}) return {{{record}}} end")
            commands.append(f"{layouts[fields]}({','.join(map(lua_value, row.values()))})")
        command_table = "{" + ",".join(commands) + "}"
        fields = (f"[{lua_value(key)}]={command_table if key == 'commands' else lua_value(value)}"
                  for key, value in chapter.items())
        encoded_chapters.append("{" + ",".join(fields) + "}")
    definitions = " ".join(definitions)
    table = "{" + ",".join(encoded_chapters) + "}"
    return f"local room_story_chapters = (function() {definitions} return {table} end)()"

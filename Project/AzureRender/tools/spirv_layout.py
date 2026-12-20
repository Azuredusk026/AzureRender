"""Read decorations used by AzureRender's SPIR-V interface checks."""

import struct


def instructions(data):
    if len(data) < 20 or len(data) % 4 or data[:4] != b"\x03\x02\x23\x07":
        raise ValueError("Invalid SPIR-V header")
    words = struct.unpack(f"<{len(data) // 4}I", data)
    cursor = 5
    while cursor < len(words):
        header = words[cursor]
        end = cursor + (header >> 16)
        if end <= cursor or end > len(words):
            raise ValueError("Malformed SPIR-V instruction")
        yield header & 0xFFFF, words[cursor + 1:end]
        cursor = end


def _string(words):
    return struct.pack(f"<{len(words)}I", *words).split(b"\0", 1)[0].decode("utf-8")


class Layout:
    """Keep type IDs distinct even when local and buffer types have the same name."""

    def __init__(self, data):
        self.names = {}
        self.member_names = {}
        self.offsets = {}
        self.structs = {}
        self.scalars = {}
        self.arrays = {}
        self.strides = {}
        bindings = {}
        locations, components, storage = {}, {}, {}
        for opcode, args in instructions(data):
            if opcode == 5:  # OpName
                self.names[args[0]] = _string(args[1:])
            elif opcode == 6:  # OpMemberName
                self.member_names[args[:2]] = _string(args[2:])
            elif opcode == 21 and args[1:] == (32, 0):  # OpTypeInt
                self.scalars[args[0]] = "uint32"
            elif opcode == 22 and args[1] == 32:  # OpTypeFloat
                self.scalars[args[0]] = "float32"
            elif opcode in (28, 29):  # OpTypeArray, OpTypeRuntimeArray
                self.arrays[args[0]] = args[1]
            elif opcode == 30:  # OpTypeStruct
                self.structs[args[0]] = args[1:]
            elif opcode == 59 and args[2] in (1, 3):  # OpVariable: Input, Output
                storage[args[1]] = args[2]
            elif opcode == 71 and args[1] == 30:  # Location
                locations[args[0]] = args[2]
            elif opcode == 71 and args[1] == 31:  # Component
                components[args[0]] = args[2]
            elif opcode == 71 and args[1] == 6:  # ArrayStride
                self.strides[args[0]] = args[2]
            elif opcode == 71 and args[1] == 33:  # Binding
                bindings[args[0]] = args[2]
            elif opcode == 72 and args[2] == 35:  # Offset
                self.offsets[args[:2]] = args[3]
        self.bindings = {self.names[key]: value for key, value in bindings.items() if key in self.names}
        self.inputs, self.outputs = {}, {}
        for key, location in locations.items():
            if key in storage:
                interface = self.inputs if storage[key] == 1 else self.outputs
                interface[self.names.get(key, key)] = (location, components.get(key, 0))

    def offsets_for(self, name):
        return {self.member_names[key]: offset for key, offset in self.offsets.items()
                if self.names.get(key[0]) == name and key in self.member_names}

    def strides_for(self, name):
        return {self.strides.get(key) for key, element in self.arrays.items()
                if self.names.get(element) == name}

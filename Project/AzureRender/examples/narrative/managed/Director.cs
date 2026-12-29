using Azure.Engine;
using System.Text.Json.Nodes;

namespace Narrative.Sample;

public sealed class Director : ScriptBehaviour
{
    private bool started;

    public override void Update(double delta)
    {
        if (!started)
        {
            Self.Service("narrative", "open", new JsonObject());
            started = true;
            return;
        }
        if (Self.Pressed("vn-save") || Self.Pressed("vn-load"))
        {
            Self.Service("narrative", Self.Pressed("vn-save") ? "save" : "load",
                new JsonObject { ["slot"] = "manual" });
            return;
        }
        Self.Service("narrative", "step", new JsonObject
        {
            ["seconds"] = delta, ["next"] = Self.Pressed("vn-next"), ["select"] = Self.Pressed("vn-choose")
        });
    }
}

using System;
using System.Text.Json.Nodes;
using Azure.Engine;

namespace Azure.Narrative;

public sealed record GameplayReply(string Output, JsonObject? Fields = null, JsonObject? Writes = null);

// Valid for the current update only. The scene service, not the script,
// owns the pending request and its persistent state.
public sealed class GameplayFrame
{
    private AzureObject? owner;
    private JsonObject? values;
    private string? ticket;
    public double Delta { get; }
    public bool Active => ticket != null;

    internal GameplayFrame(AzureObject director, double delta, string? ticket)
    {
        owner = director;
        Delta = delta;
        this.ticket = ticket;
    }

    internal JsonObject Call(string channel, string operation, JsonObject? arguments = null) =>
        (owner ?? throw new InvalidOperationException("Expired gameplay frame"))
            .Service(channel, operation, arguments ?? new JsonObject());

    public T Read<T>(string field)
    {
        values ??= Call("blackboard", "read")["values"]!.AsObject();
        var node = values[field] ?? throw new InvalidOperationException("Unreadable field " + field);
        return node.GetValue<T>();
    }

    public void Write(JsonObject changes)
    {
        Call("blackboard", "write", new JsonObject { ["values"] = changes.DeepClone() });
        values = null;
    }

    public void Publish(string topic, JsonObject fields) =>
        Call("signals", "publish", new JsonObject { ["topic"] = topic, ["fields"] = fields.DeepClone() });

    public void Progress(JsonObject state) =>
        Call("gameplay", "progress", new JsonObject
        {
            ["ticket"] = Ticket(), ["state"] = state.DeepClone()
        });

    private string Ticket() => ticket ?? throw new InvalidOperationException("No active request");

    internal void Complete(GameplayReply reply)
    {
        var args = new JsonObject { ["ticket"] = Ticket(), ["output"] = reply.Output };
        if (reply.Fields != null) args["fields"] = reply.Fields.DeepClone();
        if (reply.Writes != null) args["writes"] = reply.Writes.DeepClone();
        Call("gameplay", "complete", args);
        ticket = null;
        values = null;
    }

    internal void Close()
    {
        ticket = null;
        values = null;
        owner = null;
    }
}

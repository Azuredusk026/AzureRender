using System;
using System.Collections.Generic;
using System.Text.Json.Nodes;
using Azure.Engine;

namespace Azure.Narrative;

// Add this source and GameplayFrame.cs to a project's script assembly.
// All calls use the public scene service API, without host-side registrations.
public sealed class GameplayModule
{
    public delegate void Message(GameplayFrame frame, JsonObject message);
    public delegate GameplayReply? Pending(GameplayFrame frame, JsonObject request);
    private readonly Dictionary<string, Message> invocations = new(StringComparer.Ordinal);
    private readonly Dictionary<string, Message> subscriptions = new(StringComparer.Ordinal);
    private readonly Dictionary<string, Pending> requests = new(StringComparer.Ordinal);
    private const int InboxBudget = 8;

    public void OnInvoke(string handler, Message callback) => invocations.Add(handler, callback);
    public void OnSignal(string topic, Message callback) => subscriptions.Add(topic, callback);
    public void OnAwait(string handler, Pending callback) => requests.Add(handler, callback);

    private static void Drain(GameplayFrame frame, Dictionary<string, Message> handlers,
                              string channel, string operation, string key)
    {
        if (handlers.Count == 0) return;
        for (int i = 0; i < InboxBudget; ++i)
        {
            var item = frame.Call(channel, operation);
            if (!item["active"]!.GetValue<bool>()) break;
            var name = item[key]!.GetValue<string>();
            if (!handlers.TryGetValue(name, out var receive))
                throw new InvalidOperationException("Unbound gameplay message " + name);
            receive(frame, item);
        }
    }

    public void Update(AzureObject director, double delta, Action<GameplayFrame>? present = null)
    {
        var work = director.Service("gameplay", "poll", new JsonObject());
        if (!work["ready"]!.GetValue<bool>()) return;
        var frame = new GameplayFrame(director, delta, work["ticket"]?.GetValue<string>());
        try
        {
            Drain(frame, invocations, "gameplay", "take", "handler");
            Drain(frame, subscriptions, "signals", "next", "topic");
            if (frame.Active)
            {
                var name = work["handler"]!.GetValue<string>();
                if (!requests.TryGetValue(name, out var run))
                    throw new InvalidOperationException("Unbound gameplay request " + name);
                var reply = run(frame, work);
                if (reply != null) frame.Complete(reply);
            }
            present?.Invoke(frame);
        }
        finally
        {
            frame.Close();
        }
    }
}

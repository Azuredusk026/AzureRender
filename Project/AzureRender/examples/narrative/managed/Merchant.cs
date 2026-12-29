using Azure.Engine;
using Azure.Narrative;
using System.Text.Json.Nodes;

namespace Narrative.Sample;

public sealed class Merchant : ScriptBehaviour
{
    private readonly GameplayModule market = new();

    public Merchant()
    {
        market.OnInvoke("trade.prepare", (frame, call) =>
            frame.Write(new JsonObject { ["prepared"] = call["params"]!["item"]!.GetValue<string>().Length > 0 }));
        market.OnSignal("receipt", (frame, note) =>
        {
            if (note["fields"]!["sold"]!.GetValue<bool>())
                frame.Write(new JsonObject { ["notices"] = frame.Read<int>("notices") + 1 });
        });
        market.OnAwait("trade.open", Trade);
    }

    private GameplayReply? Trade(GameplayFrame frame, JsonObject work)
    {
        var price = work["params"]!["price"]!.GetValue<int>();
        var item = work["params"]!["item"]!.GetValue<string>();
        var chosen = work["state"]!["selected"]!.GetValue<bool>();
        if (Self.Pressed("trade-select"))
        {
            chosen = !chosen;
            frame.Progress(new JsonObject { ["selected"] = chosen });
        }
        var coins = frame.Read<int>("coins");
        var canBuy = frame.Read<bool>("prepared") && chosen && coins >= price;
        Self.UiText("price", $"{item}   {price}");
        Self.UiVisible("trade-buy", canBuy);
        var buy = canBuy && Self.Pressed("trade-buy");
        if (!buy && !Self.Pressed("trade-leave")) return null;
        return new GameplayReply(buy ? "paid" : "cancel",
            new JsonObject { ["item"] = buy ? item : "", ["paid"] = buy ? price : 0 },
            buy ? new JsonObject { ["coins"] = coins - price, ["owned"] = true } : null);
    }

    private void Present(GameplayFrame frame)
    {
        Self.UiVisible("shop", frame.Active);
        var coins = frame.Read<int>("coins");
        var notices = frame.Read<int>("notices");
        var events = frame.Read<int>("events");
        Self.UiText("state", $"Coins {coins}   Receipts {notices}   Events {events}");
        if (Self.Pressed("trade-signal"))
            frame.Publish("bell", new JsonObject { ["balance"] = coins });
    }

    public override void Update(double delta)
    {
        var director = Self.Find("director") ?? throw new InvalidOperationException("Missing director");
        market.Update(director, delta, Present);
    }
}

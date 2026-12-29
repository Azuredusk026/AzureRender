using Azure.Engine;
using System.Text.Json.Nodes;

namespace Narrative.Sample;

public sealed class Merchant : ScriptBehaviour
{
    public override void Update(double delta)
    {
        var director = Self.Find("director") ?? throw new InvalidOperationException("Missing director");
        JsonObject Call(string channel, string op, JsonObject? data = null) =>
            director.Service(channel, op, data ?? new JsonObject());
        var work = Call("gameplay", "poll");
        if (!work["ready"]!.GetValue<bool>()) return;
        var prep = Call("gameplay", "take");
        if (prep["active"]!.GetValue<bool>() && prep["handler"]!.GetValue<string>() == "trade.prepare")
            Call("blackboard", "write", new JsonObject
            {
                ["values"] = new JsonObject { ["prepared"] = prep["params"]!["item"]!.GetValue<string>().Length > 0 }
            });

        var stock = Call("blackboard", "read")["values"]!;
        var coins = stock["coins"]!.GetValue<int>();
        var notices = stock["notices"]!.GetValue<int>();
        var events = stock["events"]!.GetValue<int>();
        var note = Call("signals", "next");
        if (note["active"]!.GetValue<bool>() && note["topic"]!.GetValue<string>() == "receipt"
            && note["fields"]!["sold"]!.GetValue<bool>())
            Call("blackboard", "write", new JsonObject { ["values"] = new JsonObject { ["notices"] = ++notices } });
        Self.UiText("state", $"Coins {coins}   Receipts {notices}   Events {events}");
        if (Self.Pressed("trade-signal"))
            Call("signals", "publish", new JsonObject
            {
                ["topic"] = "bell", ["fields"] = new JsonObject { ["balance"] = coins }
            });

        var active = work["active"]!.GetValue<bool>();
        Self.UiVisible("shop", active);
        if (!active) return;
        var ticket = work["ticket"]!.GetValue<string>();
        var price = work["params"]!["price"]!.GetValue<int>();
        var item = work["params"]!["item"]!.GetValue<string>();
        var chosen = work["state"]!["selected"]!.GetValue<bool>();
        if (Self.Pressed("trade-select"))
        {
            chosen = !chosen;
            Call("gameplay", "progress", new JsonObject
            {
                ["ticket"] = ticket, ["state"] = new JsonObject { ["selected"] = chosen }
            });
        }
        var canBuy = stock["prepared"]!.GetValue<bool>() && chosen && coins >= price;
        Self.UiText("price", $"{item}   {price}");
        Self.UiVisible("trade-buy", canBuy);
        var buy = canBuy && Self.Pressed("trade-buy");
        if (!buy && !Self.Pressed("trade-leave")) return;
        Call("gameplay", "complete", new JsonObject
        {
            ["ticket"] = ticket, ["output"] = buy ? "paid" : "cancel",
            ["fields"] = new JsonObject { ["item"] = buy ? item : "", ["paid"] = buy ? price : 0 },
            ["writes"] = buy ? new JsonObject { ["coins"] = coins - price, ["owned"] = true } : new JsonObject()
        });
        Self.UiVisible("shop", false);
    }
}

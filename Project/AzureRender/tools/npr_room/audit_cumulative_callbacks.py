"""Reconcile Room's authored callback ledger with native Player observations."""
from collections import Counter, defaultdict
import json


PENDING = "binding-pending"
WAITING_EFFECT = "bound-effect-unverified"
CONFIRMED = "effect-confirmed"
PARTIAL = "bound-partial-effect"
TARGETS = {PENDING, WAITING_EFFECT}


def identity(row):
    return row["clip"], row["source"], row["ordinal"]


def check_payload(row, event):
    expected = (row["name"], row["sourceSeconds"], row["intParameter"], row["floatParameter"],
                row["data"] if row["data"] is not None else "", row["data"] is not None,
                row["objectReferenceParameter"], row["messageOptions"], row["seconds"])
    actual = (*event[:1], *event[3:8], json.loads(event[8]), event[9], event[12])
    if actual != expected:
        raise ValueError(f"Native event payload differs for {identity(row)}")


def matched_visibility(detail):
    if not isinstance(detail, list) or len(detail) != 2 or not any(detail):
        return False
    shown, hidden = detail
    return all(visible is True for _, visible in shown) and all(visible is False for _, visible in hidden)


def effect_type(outcome, detail, following):
    if outcome in {"audio-start-queued", "interaction-audio-start", "ice-audio-start-queued", "timer-voice"}:
        if isinstance(detail, str) and type(following) in (int, float) and following > 0:
            return "audio-playback"
    elif outcome in {"audio-stop-queued", "interaction-audio-stop"} and detail and following is True:
        return "audio-stopped"
    elif outcome in {"prop-visibility", "interaction-visibility"} and matched_visibility(detail):
        return "visible-component-state"
    elif outcome == "chair" and isinstance(detail, str) and detail and following == detail:
        return "chair-state-retained"
    return None


def suppresses_restart(outcome, before, following):
    continued = {"already-playing", "interaction-audio-already-playing", "ice-audio-already-playing"}
    if outcome in continued and type(before) in (int, float) and type(following) in (int, float):
        if 0 < before < following:
            return "audio-continued-without-restart"
    return None


def audit_events(source, observations, prior_proof=None):
    prior = prior_proof or {}
    known = {identity(row): row for row in source}
    if len(known) != len(source) or not prior.keys() <= known.keys():
        raise ValueError("Invalid source callback identities")
    collected = defaultdict(list)
    unplanned = 0
    for tick, selected, event, outcome, detail, following, *initial in observations:
        key = (event[13], event[1], event[2])
        if key not in known:
            raise ValueError(f"Unknown native event identity {key}")
        check_payload(known[key], event)
        if selected != key[0]:
            unplanned += 1
            continue
        kind = effect_type(outcome, detail, following)
        before = initial[0] if initial else False
        partial = ("drink-amount-state" if outcome == "drink-state-changed" and isinstance(detail, list)
                   and len(detail) == 3 and detail[0] != detail[1] else None)
        collected[key].append({"tick": tick, "state": event[10], "clock": event[11], "outcome": outcome,
                               "detail": detail, "before": before, "following": following, "effectEvidence": kind,
                               "partialEvidence": partial, "suppressionEvidence": suppresses_restart(outcome, before, following)})

    classes, effects, outcomes = Counter(), Counter(), Counter()
    suppressions, partials = Counter(), Counter()
    target_matches = 0
    report = []
    for row in source:
        key = identity(row)
        original = row["classification"]
        matches = collected[key]
        effect = next((item["effectEvidence"] for item in matches if item["effectEvidence"]), None)
        current = original
        if key in prior:
            current = CONFIRMED
        elif original in TARGETS and matches:
            target_matches += 1
            outcomes.update(item["outcome"] for item in matches)
            partial = next((item["partialEvidence"] for item in matches if item["partialEvidence"]), None)
            suppression = next((item["suppressionEvidence"] for item in matches if item["suppressionEvidence"]), None)
            if suppression:
                suppressions[suppression] += 1
            if effect:
                current = CONFIRMED
                effects[effect] += 1
            elif partial:
                current = PARTIAL
                partials[partial] += 1
        classes[current] += 1
        report.append({**row, "classification": current, "priorClassification": original, "priorProof": prior.get(key),
                       "targetDispatchCount": len(matches), "nativeObservations": matches})
    return {"sourceCount": len(source), "observations": len(observations), "targetMatches": target_matches,
            "classification": dict(classes), "targetOutcomes": dict(outcomes), "verifiedEffects": dict(effects),
            "unplannedObservationCount": unplanned, "verifiedSuppressions": dict(suppressions),
            "partialEffects": dict(partials), "events": report}

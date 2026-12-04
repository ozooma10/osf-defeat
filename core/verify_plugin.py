"""Verify the installed-format core records and their consumers after a Spriggit readback."""
import json
from pathlib import Path
import re
import sys

import yaml


def records(directory):
    result = {}
    for path in directory.rglob("*.yaml"):
        record = yaml.safe_load(path.read_text(encoding="utf-8-sig"))
        if "EditorID" in record:
            result[record["EditorID"]] = record
    return result


def properties(script):
    return {p["Name"]: p["Object"] for p in script["Properties"]}


def verify(readback):
    repo = Path(__file__).resolve().parent.parent
    src = records(repo / "core/Plugin")
    built = records(readback)
    assert src.keys() == built.keys(), "Built ESM differs from authored form inventory"
    scripts = repo / "dist/Scripts"
    forms = {r["FormKey"] for r in built.values()}
    for name, record in built.items():
        original = src[name]
        if "VirtualMachineAdapter" not in original:
            continue
        expected = original["VirtualMachineAdapter"]["Scripts"][0]
        script = record["VirtualMachineAdapter"]["Scripts"][0]
        assert script["Name"] == expected["Name"] and properties(script) == properties(expected), name
        body = (scripts / "Source" / (script["Name"] + ".psc")).read_text(encoding="utf-8-sig")
        mandatory = re.findall(r"(?im)^\w+ Property (\w+) Auto Const Mandatory\b", body)
        assert set(mandatory) == set(properties(script)), f"Unbound or obsolete properties on {name}"
        assert all(target in forms or target.endswith(":Starfield.esm") for target in properties(script).values()), name
        assert set(record["Data"].get("Flags", [])) == set(original["Data"]["Flags"]), name
        assert (scripts / (script["Name"] + ".pex")).read_bytes()[:4] == bytes.fromhex("dec057fa"), name

    rules = [json.loads(f.read_text(encoding="utf-8-sig")) for f in
             (repo / "dist/SFSE/OSFDefeat/Consequences/Player").glob("*.json")]
    ids = {r["id"] for r in rules}
    assert ids == {"osfdefeat.default.down_then_recover", "osfdefeat.core.robbed", "osfdefeat.core.custody"}
    for rule in rules:
        assert rule["requiresAcceptance"] and rule["recoveryMode"] == "held" and rule["quest"] in built
        assert rule["conditions"]["cause"] == "health" and rule["domain"] == "onfoot"
    option = built["OSFDefeatCoreFatalReengagement"]
    assert option["FormKey"] == "000807:OSFDefeatCore.esm"
    assert option["Data"] == src["OSFDefeatCoreFatalReengagement"]["Data"]
    assert option["Data"]["Value1"] == 1 and option["Data"]["Value2"] == 1
    assert option["FormKey"] in built["OSFDefeatCoreOptions"]["Options"]["GameplayOptions"]
    assert "StartGameEnabled" in built["OSFDefeatCoreRecoveryQuest"]["Data"]["Flags"]
    for name in ("OSFDefeatCoreAssessmentQuest", "OSFDefeatCoreAftermathQuest"):
        assert not built[name]["Data"].get("Flags"), f"{name} must be repeatable"
    print(f"Verified {len(built)} core records, three quest scripts and {len(ids)} defeat rules.")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))

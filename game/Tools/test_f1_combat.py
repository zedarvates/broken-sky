"""Local policy and wiring checks. They do not launch Unreal or join a realm."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1] / "Source/BrokenSky"
COMBAT = ROOT / "Combat"
RULES = (COMBAT / "BSDuelRules.cpp").read_text(encoding="utf-8")
NET = (ROOT / "Net/BSNetCombat.cpp").read_text(encoding="utf-8")
SYSTEM = (COMBAT / "BSCombatSubsystem.cpp").read_text(encoding="utf-8")


class Policy(unittest.TestCase):
    def test_decisions(self):
        compiler = shutil.which("clang++") or shutil.which("g++")
        command = [compiler] if compiler else [shutil.which("zig"), "cc", "-target", "x86_64-freestanding"]
        if not command[0]:
            self.skipTest("C++ compiler unavailable")
        with tempfile.TemporaryDirectory() as work:
            Path(work, "policy.cpp").write_text("""#include "BSDuelMath.h"
            using namespace BSDuelMath;
            constexpr bool CheckPairs()
            {
                for (int a=-1; a<=3; ++a)
                    for (int b=-1; b<=3; ++b)
                        for (int drop=0; drop<=1; ++drop)
                        {
                            const bool expected = a>=1+drop && a<=2 && b>=1+drop && b<=2;
                            if (CanFight(true, drop, a, b, 1, 0, false, false, false) != expected)
                                return false;
                            if (CanFight(true, drop, a, b, 1, 0, false, true, false))
                                return false;
                        }
                return true;
            }
            static_assert(CheckPairs());
            static_assert(!OwnerPriority(59,60,10) && OwnerPriority(60,60,1));
            static_assert(KillXP(25,1000,0)==2500 && KillXP(25,100,10)==240);
            static_assert(Banked(3,12,16)==12 && Banked(16,23,10)==0);
            """, encoding="utf-8")
            result = subprocess.run(
                [*command, "-std=c++20", "-I", str(COMBAT), "-c", "policy.cpp", "-o", "policy.o"],
                cwd=work, capture_output=True, text=True, timeout=30,
            )
        self.assertEqual(result.returncode, 0, result.stderr)


class Hooks(unittest.TestCase):
    def test_owned_preference(self):
        handler = NET.split("FBSNetRequests::Handle(AskChoice", 1)[1].split("#endif", 1)[0]
        for check in ("Args.Ints.Num() != 2", "!Args.Actors.IsEmpty()", "SetChoice(From, Hero"):
            self.assertIn(check, handler)
        for check in ("!Body->HasAuthority()", "From->GetPawn() != Body", "Body->GetController() != From",
                      "UBSNetRealm::IsBeforeRecord(Body)", "State->HasHero()", "Unit->IsInCombat()"):
            self.assertIn(check, RULES)

    def test_combat_gates(self):
        handler = NET.split("FBSNetRequests::Handle(AskSkill,", 1)[1].split("HandleOverLimit(AskSkill", 1)[0]
        self.assertLess(handler.index("TargetFor(Unit"), handler.index("UBSDuelRules::Strike"))
        self.assertLess(handler.index("ReadAim("), handler.index("UBSDuelRules::Strike"))
        strike = RULES.split("UBSDuelRules::Strike(", 1)[1].split("UBSDuelRules::LocksXP", 1)[0]
        for check in ("IsDedicatedServer", "CanFight(", "Skill.Slot != 1", "View->bKnown",
                      "IsStunned()", "Gap > Skill.Range", "HasLineOfSight", "NextStrike > Now"):
            self.assertLess(strike.index(check), strike.index("StrikeFor("))
        for check in ("Left->Consent", "Right->Consent", "GuildCombatAllowed(A, B)", "AreTogether", "SafePlaces", "GetLevel()"):
            self.assertIn(check, RULES)

    def test_kill_rewards(self):
        kill = RULES.split("void UBSDuelRules::ResolveKill", 1)[1]
        for gate in ("IsDedicatedServer", "!Defeated->IsDead()", "!CanFight(", "!Net->AllowDuelReward"):
            self.assertLess(kill.index(gate), kill.index("GiveExperience("))
        self.assertLess(kill.index('TEXT("pvp_drop")'), kill.index("RemoveFromSlot("))
        for gate in ("Spec.bKept", 'Spec.Kind != TEXT("loot")', 'Spec.Quality != TEXT("common")'):
            self.assertLess(kill.index(gate), kill.index("RemoveFromSlot("))
        self.assertIn("Pair(FMath::Min(A, B), FMath::Max(A, B))", NET)

    def test_initial_tag_and_gear(self):
        hit = NET.split("void UBSNetCombatSubsystem::HandleHit(", 1)[1]
        self.assertLess(hit.index("Target->GetTagger() == Source"), hit.index("Tag.At ="))
        self.assertLess(hit.index("Tag.Owner.Get() != Source"), hit.index("Tag.At ="))
        self.assertIn("LootTags.RemoveAndCopyValue(Unit, Tag)", NET)
        self.assertIn("LootMode == 1 && bOwnerPriority && bKillerTakes", SYSTEM)
        death = SYSTEM.split("void UBSCombatSubsystem::NoteDeath(", 1)[1]
        self.assertLess(death.index("FBSNet::RunsWorldRules"), death.index("ApplyGearWear(Unit)"))
        self.assertLess(death.index("ApplyGearWear(Unit)"), death.index("ResolveKill(Killer, Unit)"))

    def test_active_progression_rules_have_a_consumer(self):
        import json
        data = ROOT.parents[1] / "Content/BrokenSky/Data/realm_rules.json"
        doc = json.loads(data.read_text(encoding="utf-8"))
        active = {r["id"] for group in doc["groups"] for r in group["rules"] if r["active"]}
        consumers = (COMBAT / "BSCombatComponent.cpp").read_text(encoding="utf-8")
        consumers += (ROOT / "Net/BSWorldRules.cpp").read_text(encoding="utf-8")
        self.assertIn("UBSDuelRules::LevelCap(", consumers)
        self.assertIn("UBSDuelRules::LocksXP(", consumers)
        self.assertIn("!Pawn->IsPlayerControlled()", RULES)
        self.assertIn("UBSNetRealm::Get(Unit)", RULES)
        for key, method in (("overflow", "Overflow"), ("guest_cap", "LevelCap"), ("personal_lock", "LocksXP")):
            if key in active:
                self.assertIn(f"UBSDuelRules::{method}(", consumers, key)


if __name__ == "__main__":
    unittest.main()

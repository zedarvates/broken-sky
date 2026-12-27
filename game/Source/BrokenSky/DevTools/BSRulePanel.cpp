#include "BSDevSubsystem.h"
#include "BSGameState.h"
#include "BSWorldRules.h"
#include "SBSDevPanel.h"
#include "Engine/World.h"

namespace BSRulePanel
{
	constexpr int32 Favorites = -1;
	constexpr int32 Tools = -2;
	constexpr int32 Search = -3;
	constexpr int32 Changes[] = { -100, -10, -1, 1, 10, 100 };

	FString Display(const FBSRuleSpec& Spec, int32 Value)
	{
		if (Spec.Key == TEXT("weather"))
		{
			static const TCHAR* Names[] = { TEXT("Clear"), TEXT("Cloudy"), TEXT("Mist"), TEXT("Storm") };
			if (Value >= 0 && Value < 4) return Names[Value];
		}
		if (Spec.Max == 1) return Value ? TEXT("On") : TEXT("Off");
		return FString::FromInt(Value) + Spec.Unit;
	}
}

void UBSDevSubsystem::BuildRulePage(TArray<FBSDevSection>& Out) const
{
	using namespace BSRulePanel;
	if (GetWorld()->GetNetMode() == NM_Client && !HasRealmPanelAccess()) return;
	const auto& Catalog = FBSWorldRules::Get();
	const auto* GS = GetWorld()->GetGameState<ABSGameState>();
	auto& Nav = Out.AddDefaulted_GetRef();
	Nav.Title = TEXT("General rules");
	if (!GS || !Catalog.Valid(GS->RulesSnapshot()))
	{
		Nav.Note = TEXT("Waiting for a compatible realm template.");
		return;
	}
	const auto& Current = GS->RulesSnapshot();
	const bool bDirty = !RuleDraft.IsEmpty();
	const auto& Values = bDirty ? RuleDraft : Current;
	const bool bStale = bDirty && DraftRevision != GS->RuleRevision();
	Nav.Columns = 5;
	auto Button = [](FBSDevRow& Row, const FString& Label, const TCHAR* Command, int32 Index = 0, bool bOn = false, bool bEnabled = true)
	{
		auto& B = Row.Buttons.AddDefaulted_GetRef();
		B.Label = Label;
		B.Line = Command;
		B.RealmValue = Index;
		B.bOn = bOn;
		B.bEnabled = bEnabled;
	};
	auto Tab = [&](const FString& Label, int32 Index)
	{
		if (Nav.Rows.IsEmpty() || Nav.Rows.Last().Buttons.Num() == Nav.Columns) Nav.Rows.AddDefaulted();
		Button(Nav.Rows.Last(), Label, TEXT("rule.tab"), Index, RuleGroup == Index);
	};
	for (int32 I = 0; I < Catalog.Groups.Num(); ++I) Tab(Catalog.Groups[I], I);
	Tab(TEXT("Favorites"), Favorites);
	Tab(TEXT("Profiles"), Tools);
	auto& Actions = Nav.Rows.AddDefaulted_GetRef();
	Button(Actions, TEXT("Search"), TEXT("rule.search"), 0, RuleGroup == Search);
	Button(Actions, TEXT("Apply"), TEXT("rule.apply"), 0, bDirty, bDirty && !bStale);
	Button(Actions, TEXT("Cancel"), TEXT("rule.cancel"), 0, false, bDirty);
	Button(Actions, TEXT("Restore"), TEXT("rule.restore"), 0, false, RuleGroup >= 0);
	Button(Actions, TEXT("Review"), TEXT("rule.review"), 0, false, bDirty);

	auto& Body = Out.AddDefaulted_GetRef();
	Body.Title = Catalog.Groups.IsValidIndex(RuleGroup) ? Catalog.Groups[RuleGroup] :
		RuleGroup == Favorites ? TEXT("Favorites") : RuleGroup == Tools ? TEXT("Profiles & JSON") :
		RuleGroup == Search ? TEXT("Search   ") + RuleQuery + (bRuleSearch ? TEXT("_") : TEXT("")) : TEXT("Pending changes");
	Body.Note = bStale ? TEXT("Realm changed. Cancel to reload its current settings.") :
		bDirty ? TEXT("Draft only. Apply saves the whole draft. Restore resets this category.") :
		TEXT("Realm settings. Star a rule to keep it in Favorites. Unavailable rules are locked.");
	if (RuleGroup == Tools)
	{
		Body.Columns = 3;
		Body.Note = TEXT("Presets set rewards and enemy damage. Import previews the local exchange file. Export writes the displayed values.");
		for (int32 I = 0; I < Catalog.Profiles.Num(); ++I)
		{
			if (I % Body.Columns == 0) Body.Rows.AddDefaulted();
			Button(Body.Rows.Last(), Catalog.Profiles[I].Label, TEXT("rule.profile"), I);
		}
		auto& Files = Body.Rows.AddDefaulted_GetRef();
		Button(Files, TEXT("Import JSON"), TEXT("rule.import"));
		Button(Files, TEXT("Export JSON"), TEXT("rule.export"));
		Button(Files, TEXT("Reset all"), TEXT("rule.all"));
		return;
	}
	for (int32 I = 0; I < Catalog.Specs.Num(); ++I)
	{
		const auto& S = Catalog.Specs[I];
		if (RuleGroup == Favorites ? !RuleStars.Contains(I) :
			RuleGroup == Search ? (!RuleQuery.IsEmpty() && !S.Label.Contains(RuleQuery) && !S.Key.Contains(RuleQuery)) :
			RuleGroup == -4 ? Current[I] == Values[I] : S.Group != RuleGroup) continue;
		auto& Row = Body.Rows.AddDefaulted_GetRef();
		Row.Label = S.Label;
		if (Values[I] != Current[I]) Row.Note = TEXT("* ");
		Row.Note += Display(S, Values[I]);
		if (!S.bActive)
		{
			Button(Row, TEXT("Unavailable"), TEXT("rule.none"), I, false, false);
			continue;
		}
		const bool bCurve = S.Key.StartsWith(TEXT("xp_")) && S.Key.Mid(3).IsNumeric();
		if (bCurve && RuleGroup == S.Group) Body.LevelCosts.Add(Values[I]);
		if (bCurve)
		{
			for (int32 J = 0; J < 6; ++J)
				Button(Row, FString::Printf(TEXT("%+d"), Changes[J]), TEXT("rule.delta"), I * 6 + J);
			continue;
		}
		Button(Row, RuleStars.Contains(I) ? TEXT("Unstar") : TEXT("Star"), TEXT("rule.star"), I, RuleStars.Contains(I));
		if (S.Max == 1)
		{
			Button(Row, TEXT("On"), TEXT("rule.on"), I, Values[I] != 0);
			Button(Row, TEXT("Off"), TEXT("rule.off"), I, Values[I] == 0);
		}
		else
		{
			for (int32 J = 1; J <= 4; ++J)
				Button(Row, FString::Printf(TEXT("%+d"), Changes[J] * S.Step), TEXT("rule.delta"), I * 6 + J);
		}
	}
	if (RuleGroup == -4)
	{
		int32 Changed = 0;
		for (int32 I = 0; I < Values.Num(); ++I)
			if (Current[I] != Values[I] && Body.Rows.IsValidIndex(Changed))
				Body.Rows[Changed++].Note = Display(Catalog.Specs[I], Current[I]) + TEXT(" > ") + Display(Catalog.Specs[I], Values[I]);
	}
	if (Body.Rows.IsEmpty()) Body.Note = TEXT("No matching rules.");
	if (!Body.LevelCosts.IsEmpty()) Body.Note = TEXT("XP per level, scaled to the highest cost. Restore resets the whole curve.");
	if (Body.Title == TEXT("Rested XP")) Body.Note = TEXT("Dedicated Unreal realm only. Enable rest and offline accrual. Rates use the next level cost.");
	if (Body.Title == TEXT("World bosses")) Body.Note = TEXT("Cragback at Grounded Rock. Quorum within 100 m at spawn. Random delay varies by 10%.");
	if (Body.Title == TEXT("World")) Body.Note = TEXT("Enable the cycle for weather. A day length of zero freezes time.");
}

void UBSDevSubsystem::PressRule(const FBSDevButton& Button)
{
	using namespace BSRulePanel;
	const auto& Catalog = FBSWorldRules::Get();
	auto* GS = GetWorld()->GetGameState<ABSGameState>();
	if (!GS || !Catalog.Valid(GS->RulesSnapshot())) return;
	const FString& Op = Button.Line;
	const int32 N = Button.RealmValue;
	EndPlayerSearch();
	if (Op == TEXT("rule.tab") || Op == TEXT("rule.search") || Op == TEXT("rule.review"))
	{
		RuleGroup = Op == TEXT("rule.search") ? Search : Op == TEXT("rule.review") ? -4 : N;
		bRuleSearch = RuleGroup == Search;
		if (Panel.IsValid()) Panel->OnPageChanged();
		return;
	}
	if (Op == TEXT("rule.star"))
	{
		if (!RuleStars.Remove(N)) RuleStars.Add(N);
		return;
	}
	if (Op == TEXT("rule.cancel")) { RuleDraft.Reset(); return; }
	if (Op == TEXT("rule.export"))
	{
		const bool bOK = Catalog.Write(Catalog.ExchangePath(), RuleDraft.IsEmpty() ? GS->RulesSnapshot() : RuleDraft);
		Say(bOK ? TEXT("Exported Saved/Config/realm_rules.exchange.json") : TEXT("Export failed."), !bOK);
		return;
	}
	if (Op == TEXT("rule.apply"))
	{
		if (RuleDraft.IsEmpty() || DraftRevision != GS->RuleRevision()) return;
		if (GetWorld()->GetNetMode() == NM_Client)
		{
			FBSDevButton Request;
			Request.Line = TEXT("gamerule");
			Request.RealmValue = DraftRevision;
			PressRealmButton(Request);
			return;
		}
		const bool bOK = GS->CommitRules(DraftRevision, Catalog.Pack(RuleDraft));
		if (bOK) RuleDraft.Reset();
		Say(bOK ? TEXT("World rules applied.") : TEXT("Could not save world rules."), !bOK);
		return;
	}
	if (RuleDraft.IsEmpty())
	{
		DraftRevision = GS->RuleRevision();
		RuleDraft = GS->RulesSnapshot();
	}
	if (Op == TEXT("rule.import"))
	{
		const bool bOK = Catalog.Read(Catalog.ExchangePath(), RuleDraft);
		Say(bOK ? TEXT("Imported to draft. Review before applying.") : TEXT("Invalid or missing exchange file."), !bOK);
	}
	else if (Op == TEXT("rule.all")) RuleDraft = Catalog.Defaults;
	else if (Op == TEXT("rule.restore"))
	{
		for (int32 I = 0; I < Catalog.Specs.Num(); ++I)
			if (Catalog.Specs[I].Group == RuleGroup) RuleDraft[I] = Catalog.Defaults[I];
	}
	else if (Op == TEXT("rule.profile") && Catalog.Profiles.IsValidIndex(N))
	{
		for (const auto& Pair : Catalog.Profiles[N].Changes) RuleDraft[Pair.Key] = Pair.Value;
	}
	else
	{
		const bool bDelta = Op == TEXT("rule.delta");
		const int32 I = bDelta ? N / 6 : N;
		if (N >= 0 && Catalog.Specs.IsValidIndex(I) && Catalog.Specs[I].bActive)
		{
			const auto& S = Catalog.Specs[I];
			RuleDraft[I] = bDelta ? FMath::Clamp(RuleDraft[I] + Changes[N % 6] * S.Step, S.Min, S.Max) : int32(Op == TEXT("rule.on"));
		}
	}
	if (RuleDraft == GS->RulesSnapshot()) RuleDraft.Reset();
}

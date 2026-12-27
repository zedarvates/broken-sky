#include "SBSMarket.h"
#include "BSGameState.h"
#include "SBSHud.h"
#include "BSUIBag.h"
#include "BSUIPaint.h"
#include "BSUISubsystem.h"
#include "BSNetRequests.h"
#include "BSText.h"

int32 SBSMarket::OnPaint(const FPaintArgs&, const FGeometry& Geo, const FSlateRect&, FSlateWindowElementList& Elements,
	int32 Layer, const FWidgetStyle& Tint, bool) const
{
	Hits.Reset();
	auto* UI = Owner.Get();
	auto* Trade = UBSP2PTradeSubsystem::Get(UI);
	if (!Trade || !UI->GetStyle().IsLoaded()) return Layer;
	if (Opening != UI->MarketOpening)
	{
		Opening = UI->MarketOpening;
		Tab = Offset = 0;
		Selected = {};
		bConfirm = bEditing = false;
	}
	const bool Fr = FBSText::GetLanguage().StartsWith(TEXT("fr"));
	auto L = [Fr](const TCHAR* French, const TCHAR* English) { return FString(Fr ? French : English); };
	const auto& Bag = UI->GetBag();
	auto& Kit = UI->GetStyle();
	FBSUIPaint P(Kit, Geo, Elements, Layer + 1, Tint.GetColorAndOpacityTint().A);
	const FVector2f Mouse(Geo.AbsoluteToLocal(FVector2D(UI->GetPointerAbsolute())));
	auto Box = [](float X, float Y, float W, float H) { return FBox2f(FVector2f(X,Y), FVector2f(X+W,Y+H)); };
	auto Label = [&](float X, float Y, float W, const FString& S, FName Color = TEXT("ivory"), bool Bold = false, EBSUIAlign Align = EBSUIAlign::Left)
	{
		P.Text(FBSText::Raw(S), Kit.Type(Bold ? TEXT("body.bold") : TEXT("body")), Box(X,Y,W,26), Kit.Color(Color), Align);
	};
	auto Button = [&](float X, float Y, float W, const FString& S, EHit Kind, int32 Value = 0, bool Primary = false, bool Enabled = true)
	{
		const auto R = Box(X,Y,W,34);
		P.Button(R, S, R.IsInside(Mouse), false, Enabled, Primary, true);
		if (Enabled) Hits.Add(FHit{R,Kind,Value,{}});
	};
	auto Money = [&](float Right, float Y, int64 Value)
	{
		Label(Right-138,Y,114,FString::Printf(TEXT("%lld"),Value),TEXT("ivory"),false,EBSUIAlign::Right);
		P.Piece(TEXT("coin_silver"),Box(Right-18,Y+4,18,18));
	};
	const auto Frame = Box(0,0,960,574);
	BSUIPaintWindowFrame(P,Frame,L(TEXT("Hôtel des ventes"),TEXT("Auction house")),Mouse);
	Hits.Add(FHit{BSUIWindowCloseButton(Frame),EHit::Close,0,{}});
	Money(895,14,Bag.GetMoney());
	const FString Tabs[] = {L(TEXT("Acheter"),TEXT("Buy")),L(TEXT("Vendre"),TEXT("Sell")),L(TEXT("Mes annonces"),TEXT("My listings")),
		L(TEXT("Favoris"),TEXT("Favorites")),L(TEXT("Historique"),TEXT("History"))};
	for (int32 I=0; I<5; ++I) Button(22+I*151,60,146,Tabs[I],EHit::Tab,I,I==Tab);
	Button(785,60,152,L(TEXT("Actualiser"),TEXT("Refresh")),EHit::Refresh);
	const auto Rule = Kit.Color(TEXT("thread.400"),0.48f);
	P.Fill(Box(332,108,1,411),Rule);
	P.Fill(Box(639,108,1,411),Rule);
	P.Fill(Box(22,524,915,1),Rule);
	const bool Sell = Tab==1, History = Tab==4;
	const bool Online = FBSNetRequests::CanSend(UI->GetWorld());
	const double Now = FPlatformTime::Seconds();
	const auto& Query = UI->MarketSearch;
	Button(22,107,254,Query.IsEmpty() && !bEditing ? L(TEXT("Rechercher un objet"),TEXT("Search items")) : Query+(bEditing ? TEXT("|") : TEXT("")),EHit::Search,0,bEditing);
	Button(280,107,38,TEXT("×"),EHit::Clear);
	TArray<FBSMarketLot> Rows;
	auto Matches = [&](FName Id)
	{
		const auto* Spec = Bag.FindItem(Id);
		return Spec && (Query.IsEmpty() || Spec->Name.Contains(Query) || Spec->Kind.ToString().Contains(Query));
	};
	if (Sell)
	{
		for (int32 I=0; I<Bag.GetSlots().Num(); ++I)
		{
			const auto& Slot = Bag.GetSlots()[I];
			if (!Matches(Slot.ItemId) || !Trade->CanOfferBagSlot(I)) continue;
			FBSMarketLot Row;
			Row.Id = I+1;
			Row.Stack = {I,Slot.ItemId,Slot.Count};
			Row.Unit = FMath::Max(1,Bag.FindItem(Slot.ItemId)->Price);
			Rows.Add(Row);
		}
	}
	else
	{
		for (const auto& Row : History ? Trade->Receipts : Trade->Listings)
		{
			if (!Matches(Row.Stack.ItemId) || (!History && Row.End<=Now) || (Tab==2 && !Row.bMine)
				|| (Tab==3 && !Favorites.Contains(Row.Stack.ItemId))) continue;
			Rows.Add(Row);
		}
		if (!History) Rows.Sort([this](const auto& A,const auto& B){ return bDescending ? A.Unit>B.Unit : A.Unit<B.Unit; });
	}
	Offset = FMath::Clamp(Offset,0,FMath::Max(0,Rows.Num()-7));
	Label(24,145,185,Sell ? L(TEXT("Sac"),TEXT("Bag")) : Tabs[Tab],TEXT("ivory.dim"));
	if (!Sell && !History) Button(200,143,118,bDescending ? L(TEXT("Prix −"),TEXT("Price −")) : L(TEXT("Prix +"),TEXT("Price +")),EHit::Sort);
	const auto* Current = Rows.FindByPredicate([this](const FBSMarketLot& R){ return R.Id==Selected.Id && R.Stack.ItemId==Selected.Stack.ItemId; });
	if (!Current || (Sell && Selected.Stack.Count>Current->Stack.Count))
	{
		Selected = Rows.IsEmpty() ? FBSMarketLot{} : Rows[Offset];
		bConfirm = false;
	}
	for (int32 I=0; I<7 && I+Offset<Rows.Num(); ++I)
	{
		const auto& Row = Rows[I+Offset];
		const auto* Item = Bag.FindItem(Row.Stack.ItemId);
		const float Y = 179+I*43;
		const auto R = Box(22,Y,296,41);
		Hits.Add(FHit{R,EHit::Select,0,Row});
		P.Fill(R,Kit.Color(TEXT("thread.400"),Row.Id==Selected.Id ? 0.26f : R.IsInside(Mouse) ? 0.16f : 0.045f));
		const auto Icon = Box(25,Y+1,39,39);
		P.Item(Item->Icon,Icon,Item->QualityToken,false);
		BSUIPaintItemQuality(P,Icon,Item->QualityToken);
		Label(70,Y-2,241,Item->Name,Item->QualityToken);
		Label(70,Y+16,110,FString::Printf(TEXT("× %d"),Row.Stack.Count),TEXT("ivory.dim"));
		if (!Sell) Money(308,Y+16,Row.Unit);
	}
	if (Rows.IsEmpty()) Label(26,202,285,L(TEXT("Aucun objet à afficher"),TEXT("No matching items")),TEXT("ivory.dim"));
	Button(22,483,46,TEXT("<"),EHit::Page,-7,false,Offset>0);
	Button(272,483,46,TEXT(">"),EHit::Page,7,false,Offset+7<Rows.Num());
	Label(72,487,196,FString::Printf(TEXT("%d – %d / %d"),Rows.IsEmpty()?0:Offset+1,FMath::Min(Offset+7,Rows.Num()),Rows.Num()),TEXT("ivory.dim"),false,EBSUIAlign::Centre);
	const auto& Stack = Selected.Stack;
	const auto* Item = Bag.FindItem(Stack.ItemId);
	if (Item)
	{
		P.Item(Item->Icon,Box(350,114,49,49),Item->QualityToken,false);
		Label(409,112,215,Item->Name,Item->QualityToken,true);
		Label(409,139,210,Item->Kind.ToString(),TEXT("ivory.dim"));
		Button(350,177,273,Favorites.Contains(Item->Id) ? L(TEXT("Retirer des favoris"),TEXT("Remove favorite")) : L(TEXT("Ajouter aux favoris"),TEXT("Add favorite")),EHit::Star);
		TArray<int32> Prices;
		for (const auto& Row : Trade->Listings)
			if (Row.End>Now && Row.Stack.ItemId==Item->Id) Prices.Add(Row.Unit);
		Prices.Sort();
		Label(350,227,273,L(TEXT("Marché actuel"),TEXT("Current market")),TEXT("ivory"),true);
		Label(350,263,165,L(TEXT("Lots disponibles"),TEXT("Lots available")),TEXT("ivory.dim"));
		Label(525,263,95,FString::FromInt(Prices.Num()),TEXT("ivory"),false,EBSUIAlign::Right);
		Label(350,296,145,L(TEXT("Prix marchand"),TEXT("Vendor price")),TEXT("ivory.dim"));
		Money(620,296,Item->Price);
		if (!Prices.IsEmpty())
		{
			Label(350,329,145,L(TEXT("Minimum"),TEXT("Lowest")),TEXT("ivory.dim"));
			Money(620,329,Prices[0]);
			Label(350,362,145,L(TEXT("Médiane haute"),TEXT("Upper median")),TEXT("ivory.dim"));
			Money(620,362,Prices[Prices.Num()/2]);
			const int32 N = FMath::Min(Prices.Num(),12);
			for (int32 I=0; I<N; ++I)
			{
				const float H = FMath::Max(2.f,56.f*Prices[I]/Prices[N-1]);
				P.Fill(Box(351+I*269.f/N,452-H,269.f/N-4,H),Kit.Color(TEXT("thread.400"),0.75f));
			}
			if (Sell)
			{
				Button(350,472,86,L(TEXT("Rapide"),TEXT("Quick")),EHit::Suggest,FMath::Max(1,Prices[0]-1));
				Button(442,472,86,L(TEXT("Marché"),TEXT("Market")),EHit::Suggest,Prices[Prices.Num()/2]);
				Button(534,472,86,L(TEXT("Patient"),TEXT("Patient")),EHit::Suggest,Prices.Last());
			}
			else Label(350,475,274,L(TEXT("Prix unitaires croissants"),TEXT("Unit prices, lowest first")),TEXT("ivory.dim"));
		}
		Label(657,110,270,Sell ? L(TEXT("Mise en vente"),TEXT("New listing")) : Selected.bMine ?
			(History ? L(TEXT("Vente"),TEXT("Sold")) : L(TEXT("Votre annonce"),TEXT("Your listing"))) : Tabs[Tab],TEXT("ivory"),true);
		Label(657,152,138,L(TEXT("Prix unitaire"),TEXT("Unit price")),TEXT("ivory.dim"));
		Money(928,152,Selected.Unit);
		if (Sell)
		{
			const int32 Steps[] = {-100,-10,-1,1,10,100};
			for (int32 I=0; I<6; ++I)
				Button(655+I*47,185,45,FString::Printf(TEXT("%+d"),Steps[I]),EHit::Price,Steps[I]);
		}
		Label(657,235,152,L(TEXT("Quantité"),TEXT("Quantity")),TEXT("ivory.dim"));
		Label(807,235,120,FString::FromInt(Stack.Count),TEXT("ivory"),true,EBSUIAlign::Right);
		if (Sell)
		{
			Button(655,265,80,TEXT("−"),EHit::Quantity,-1);
			Button(741,265,80,TEXT("+"),EHit::Quantity,1);
			Button(827,265,104,TEXT("Max"),EHit::Quantity,0);
			Label(657,308,265,L(TEXT("Durée en ligne"),TEXT("Online duration")),TEXT("ivory.dim"));
			int32 X = 655;
			for (int32 H : {2,8,24})
			{
				Button(X,339,88,FString::Printf(TEXT("%d h"),H),EHit::Duration,H,H==Hours);
				X+=94;
			}
		}
		else if (!History)
		{
			Label(657,285,150,L(TEXT("Temps restant"),TEXT("Remaining")),TEXT("ivory.dim"));
			Label(805,285,122,FString::Printf(TEXT("%lld min"),FMath::CeilToInt((Selected.End-Now)/60)),TEXT("ivory"),false,EBSUIAlign::Right);
		}
		P.Fill(Box(657,393,271,1),Rule);
		const int64 Total = int64(Stack.Count)*Selected.Unit;
		if (Sell && Total > 0 && Total <= MAX_int32)
		{
			const int32 Listing = ABSGameState::Rule(UI, TEXT("listing_tax"), 0);
			const int32 Sale = ABSGameState::Rule(UI, TEXT("auction_tax"), 0);
			if (Listing || Sale)
				Label(657,435,272,Fr ? FString::Printf(TEXT("Dépôt %lld   Net vendu %lld"), (Total * Listing + 99) / 100, Total * (100 - Sale) / 100)
					: FString::Printf(TEXT("Listing %lld   Sale net %lld"), (Total * Listing + 99) / 100, Total * (100 - Sale) / 100),TEXT("ivory.dim"));
		}
		Label(657,406,135,L(TEXT("Total du lot"),TEXT("Lot total")),TEXT("ivory"),true);
		Money(928,406,Total);
		if (!History)
		{
			const bool Funds = Sell || Selected.bMine || Total<=Bag.GetMoney();
			const FString Action = Sell ? L(TEXT("Publier"),TEXT("Post")) : Selected.bMine ? L(TEXT("Retirer"),TEXT("Withdraw")) : Tabs[0];
			Button(656,466,275,!Funds ? L(TEXT("Fonds insuffisants"),TEXT("Insufficient funds")) :
				bConfirm ? L(TEXT("Confirmer"),TEXT("Confirm")) : Action,EHit::Action,0,true,Online && Funds && Total<=MAX_int32 && Trade->MarketStatus!=TEXT("waiting"));
		}
	}
	else
	{
		Label(352,120,560,L(TEXT("Aucun lot sélectionné"),TEXT("No lot selected")),TEXT("ivory"),true);
		Label(352,165,560,L(TEXT("Ouvrez Vendre pour choisir un objet du sac."),TEXT("Choose Sell to list an item from your bag.")),TEXT("ivory.dim"));
	}
	const FString& Status = Trade->MarketStatus;
	FString Message = L(TEXT("Vendeur connecté requis · Laissez le lot dans sa case du sac."),TEXT("Seller must stay online. Keep the lot in its bag slot."));
	if (!Online) Message = L(TEXT("Aperçu solo · Rejoignez un royaume pour acheter ou vendre."),TEXT("Solo preview · Join a realm to trade."));
	else if (Status==TEXT("posted")) Message = L(TEXT("Annonce publiée · Gardez le lot dans sa case et restez connecté."),TEXT("Posted · Keep the lot in its slot and stay online."));
	else if (Status==TEXT("waiting")) Message = L(TEXT("En attente du royaume…"),TEXT("Waiting for realm…"));
	else if (Status==TEXT("sold")) Message = L(TEXT("Lot vendu"),TEXT("Lot sold"));
	else if (Status==TEXT("bought")) Message = L(TEXT("Achat effectué"),TEXT("Purchase completed"));
	else if (Status==TEXT("withdrawn")) Message = L(TEXT("Annonce retirée"),TEXT("Listing withdrawn"));
	else if (Status==TEXT("bag_full")) Message = L(TEXT("Sac plein"),TEXT("Bag full"));
	else if (Status==TEXT("limit")) Message = L(TEXT("Une annonce par case, huit maximum."),TEXT("One listing per slot, eight maximum."));
	else if (Status!=TEXT("ready")) Message = L(TEXT("Opération refusée · Actualisez les annonces."),TEXT("Request refused · Refresh listings."));
	Label(24,531,910,Message,TEXT("ivory.dim"));
	return P.GetLayer()+1;
}

FReply SBSMarket::OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
{
	auto* UI = Owner.Get();
	auto* Trade = UBSP2PTradeSubsystem::Get(UI);
	if (!Trade || Event.GetEffectingButton()!=EKeys::LeftMouseButton) return FReply::Handled();
	const FVector2f Pos(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
	using EMarket = UBSP2PTradeSubsystem::EMarket;
	bEditing = false;
	for (const auto& Hit : Hits)
	{
		if (!Hit.Rect.IsInside(Pos)) continue;
		const int32 V = Hit.Value;
		if (Hit.Kind!=EHit::Action) bConfirm = false;
		switch (Hit.Kind)
		{
		case EHit::Close: UI->ShowMarket(false); break;
		case EHit::Tab: Tab = V; Offset = 0; Selected = {}; break;
		case EHit::Refresh: Trade->MarketRequest(EMarket::Browse); break;
		case EHit::Search: bEditing = true; return FReply::Handled().SetUserFocus(SharedThis(this));
		case EHit::Clear: UI->MarketSearch.Reset(); Offset = 0; break;
		case EHit::Star:
			if (!Favorites.Remove(Selected.Stack.ItemId)) Favorites.Add(Selected.Stack.ItemId);
			break;
		case EHit::Sort: bDescending = !bDescending; Offset = 0; break;
		case EHit::Page: Offset += V; break;
		case EHit::Select: Selected = Hit.Lot; break;
		case EHit::Suggest: Selected.Unit = V; break;
		case EHit::Price: Selected.Unit = FMath::Clamp<int64>(int64(Selected.Unit)+V,1,MAX_int32); break;
		case EHit::Quantity:
		{
			const auto& Slots = UI->GetBag().GetSlots();
			if (Slots.IsValidIndex(Selected.Stack.BagSlot))
			{
				const int32 Max = Slots[Selected.Stack.BagSlot].Count;
				if (Max>0) Selected.Stack.Count = V ? FMath::Clamp<int64>(int64(Selected.Stack.Count)+V,1,Max) : Max;
			}
			break;
		}
		case EHit::Duration: Hours = V; break;
		case EHit::Action:
			if (!bConfirm) { bConfirm = true; break; }
			bConfirm = false;
			if (Trade->MarketStatus!=TEXT("waiting"))
			{
				Trade->MarketRequest(Tab==1 ? EMarket::Post : Selected.bMine ? EMarket::Withdraw : EMarket::Buy,
					Tab==1 ? Selected.Stack.BagSlot : Selected.Id, Selected.Stack.ItemId,Selected.Stack.Count,Selected.Unit,Hours);
			}
			break;
		}
		break;
	}
	return FReply::Handled().ClearUserFocus();
}

FReply SBSMarket::OnMouseWheel(const FGeometry&, const FPointerEvent& Event)
{
	Offset += Event.GetWheelDelta()>0 ? -1 : 1;
	bConfirm = false;
	return FReply::Handled();
}

FReply SBSMarket::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
	if (!bEditing || !Owner.IsValid()) return FReply::Unhandled();
	if (Event.GetKey()==EKeys::Enter || Event.GetKey()==EKeys::Escape)
	{
		bEditing = false;
		return FReply::Handled().ClearUserFocus();
	}
	if (Event.GetKey()==EKeys::BackSpace && !Owner->MarketSearch.IsEmpty()) Owner->MarketSearch.LeftChopInline(1);
	return FReply::Handled();
}

FReply SBSMarket::OnKeyChar(const FGeometry&, const FCharacterEvent& Event)
{
	if (!bEditing || !Owner.IsValid()) return FReply::Unhandled();
	if (Event.GetCharacter()>=32 && Owner->MarketSearch.Len()<48) Owner->MarketSearch.AppendChar(Event.GetCharacter());
	Offset = 0;
	return FReply::Handled();
}

#include "BSDevAddons.h"
#include "BSText.h"
#include "Framework/Application/SlateApplication.h"
#include "BSDevSubsystem.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "BSUIPaint.h"
#include "SBSHud.h"
#include "BrokenSky.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "IPlatformCrypto.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace BSLocalAddons
{
	// Only translate presentation strings. BSDevClick, JSON choices and package IDs use stable source labels.
	bool IsFrench() { return FBSText::GetLanguage().StartsWith(TEXT("fr")); }

	FString FrenchLabel(const FString& Source)
	{
		static const TMap<FString, FString> Labels = {
			{TEXT("Prev"), TEXT("Précédent")},
			{TEXT("Next"), TEXT("Suivant")},
			{TEXT("Cancel"), TEXT("Annuler")},
			{TEXT("Save"), TEXT("Enregistrer")},
			{TEXT("Confirm"), TEXT("Confirmer")},
			{TEXT("Check updates"), TEXT("Vérifier les mises à jour")},
			{TEXT("Checking..."), TEXT("Vérification…")},
			{TEXT("< Add-ons"), TEXT("< Extensions")},
			{TEXT("Professions >"), TEXT("Métiers >")},
			{TEXT("Practice >"), TEXT("Entraînement >")},
			{TEXT("Woodcutting"), TEXT("Bûcheronnage")},
			{TEXT("Carpentry"), TEXT("Menuiserie")},
			{TEXT("Fishing"), TEXT("Pêche")},
			{TEXT("Cooking"), TEXT("Cuisine")},
			{TEXT("Housing >"), TEXT("Logement >")},
			{TEXT("Housing"), TEXT("Logement")},
			{TEXT("Visitors"), TEXT("Visiteurs")},
			{TEXT("Furniture"), TEXT("Mobilier")},
			{TEXT("Invitation (s)"), TEXT("Invitation (s)")},
			{TEXT("Direct visit"), TEXT("Visite directe")},
			{TEXT("Offline visits"), TEXT("Hôte absent")},
			{TEXT("Inspect (F10)"), TEXT("Inspecter (F10)")},
			{TEXT("Server config"), TEXT("Réglages serveur")},
			{TEXT("Dungeon test"), TEXT("Tester le donjon")},
			{TEXT("Set here"), TEXT("Définir ici")},
			{TEXT("Locked"), TEXT("Verrouillé")},
			{TEXT("Update blocked"), TEXT("Mise à jour bloquée")},
			{TEXT("Up to date"), TEXT("À jour")},
			{TEXT("Installed"), TEXT("Installé")},
			{TEXT("Unavailable"), TEXT("Indisponible")},
			{TEXT("Package unavailable"), TEXT("Paquet indisponible")},
			{TEXT("Controlled by host environment"), TEXT("Géré par l’hôte")},
			{TEXT("Server / realms"), TEXT("Serveur / royaumes")},
			{TEXT("Choose a realm at login. Set here changes the dungeon test destination."), TEXT("Choisis un royaume à la connexion. « Définir ici » fixe la destination du test.")},
			{TEXT("Local preset only. Apply separately on the server."), TEXT("Profil local uniquement. À appliquer aussi sur le serveur.")},
			{TEXT("Next launch. Existing overrides and activation are preserved."), TEXT("Au redémarrage. Réglages et activation conservés.")},
			{TEXT("Restore version"), TEXT("Restaurer la version")},
			{TEXT("Confirm updates"), TEXT("Confirmer la mise à jour")},
			{TEXT("Caldeira Dungeon"), TEXT("Donjon de Caldeira")},
			{TEXT("P2P Trade"), TEXT("Échange entre joueurs")},
			{TEXT("UO Respawn Override"), TEXT("Réapparition UO")},
			{TEXT("LLM Bots"), TEXT("Bots LLM")},
			{TEXT("Compact Tracker"), TEXT("Suivi compact")},
			{TEXT("Mining"), TEXT("Minage")},
			{TEXT("Blacksmithing"), TEXT("Forge")},
			{TEXT("Herbalism"), TEXT("Herboristerie")},
			{TEXT("Alchemy"), TEXT("Alchimie")},
			{TEXT("Difficulty"), TEXT("Difficulté")},
			{TEXT("Time limit (min)"), TEXT("Durée limite (min)")},
			{TEXT("Service port"), TEXT("Port du service")},
			{TEXT("Staff pairing"), TEXT("Jumelage de l’équipe")},
			{TEXT("Timeout (s)"), TEXT("Délai (s)")},
			{TEXT("Creature"), TEXT("Créature")},
			{TEXT("Respawn (s)"), TEXT("Réapparition (s)")},
			{TEXT("Max bots"), TEXT("Bots max.")},
			{TEXT("Confidence (%)"), TEXT("Confiance (%)")},
			{TEXT("Quest limit"), TEXT("Quêtes max.")},
			{TEXT("Spacing"), TEXT("Espacement")},
			{TEXT("First recipe"), TEXT("Première recette")},
			{TEXT("Show stock"), TEXT("Afficher le stock")},
			{TEXT("easy"), TEXT("Facile")},
			{TEXT("normal"), TEXT("Normale")},
			{TEXT("hard"), TEXT("Difficile")},
			{TEXT("nightmare"), TEXT("Cauchemar")},
			{TEXT("On"), TEXT("Activé")},
			{TEXT("Off"), TEXT("Désactivé")},
			{TEXT("Check GitHub for updates. Changes apply next launch. Server presets need host setup."), TEXT("Vérifie les mises à jour sur GitHub. Application au redémarrage.")},
			{TEXT("Local catalogue or configuration unavailable. Check server/plugins and the saved profile."), TEXT("Catalogue ou configuration indisponible. Vérifie le profil et server/plugins.")},
			{TEXT("No changes saved. Check the files and try again."), TEXT("Aucun changement enregistré. Vérifie les fichiers et réessaie.")},
			{TEXT("Server preset saved locally. Apply it separately on the host."), TEXT("Profil serveur enregistré localement. Applique-le aussi sur l’hôte.")},
			{TEXT("Local profile saved for next launch. Server presets require separate host setup."), TEXT("Profil enregistré pour le prochain démarrage. Configure le serveur séparément.")},
			{TEXT("Offline test  /  Local catalogue only."), TEXT("Test hors ligne  /  Catalogue local uniquement.")},
			{TEXT("GitHub unreachable or catalogue rejected. Local packages only. Try again."), TEXT("GitHub inaccessible ou catalogue refusé. Paquets locaux uniquement. Réessaie.")},
			{TEXT("Checking GitHub..."), TEXT("Vérification sur GitHub…")},
			{TEXT("Cannot contact GitHub. Local packages only."), TEXT("GitHub inaccessible. Paquets locaux uniquement.")},
		};
		if (const FString* Found = Labels.Find(Source)) return *Found;
		return Source;
	}

	FString Localized(const FString& Source)
	{
		return IsFrench() ? FrenchLabel(Source) : Source;
	}

	using FObject = TSharedPtr<FJsonObject>;
	FObject Read(const FString& Path, FString& Source, bool bOptional = false);
	TArray<FString> Creatures()
	{
		FString Source;
		const FObject Root = Read(FPaths::ProjectContentDir() / TEXT("BrokenSky/Data/creatures.json"), Source);
		TArray<FString> Ids;
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (Root && Root->TryGetArrayField(TEXT("creatures"), Rows))
		{
			for (const auto& Row : *Rows)
			{
				const FObject* Data = nullptr;
				FString Id;
				int32 Seconds = 0;
				if (Row->TryGetObject(Data) && (*Data)->TryGetStringField(TEXT("id"), Id) && Id.StartsWith(TEXT("cr_"))
					&& (*Data)->TryGetNumberField(TEXT("respawn_s"), Seconds) && Seconds > 0) Ids.AddUnique(Id);
			}
		}
		return Ids;
	}
	struct FAddonField
	{
		FString Key, Label;
		int32 Min, Max;
		TArray<FString> Choices;
		bool IsFlag() const
		{
			return Key == TEXT("staff_pairing") || Key == TEXT("allow_direct_visit") || Key == TEXT("allow_offline_visits");
		}
		FString Display(int32 Value) const
		{
			return Choices.IsValidIndex(Value) ? Choices[Value] : FString::FromInt(Value);
		}
	};
	struct FSpec
	{
		FString Id, Package, Name, Slot, Env;
		TArray<FAddonField> Fields;
		bool bExternal = false;
	};
	const TArray<FSpec>& Specs()
	{
		static const TArray<FString> Roster = Creatures();
		static const TArray<FAddonField> ProfessionFields = {
			{TEXT("first_recipe"), TEXT("First recipe"), 1, 4, {}},
			{TEXT("show_stock"), TEXT("Show stock"), 0, 1, {}}
		};
		static const TArray<FSpec> All = {
			{TEXT("caldeira"), TEXT("caldeira-dungeon"), TEXT("Caldeira Dungeon"), TEXT("dungeon-caldeira"), TEXT("BS_CALDEIRA_ADDON"), {
				{TEXT("difficulty"), TEXT("Difficulty"), 0, 3, {TEXT("easy"), TEXT("normal"), TEXT("hard"), TEXT("nightmare")}},
				{TEXT("time_limit_minutes"), TEXT("Time limit (min)"), 1, 120, {}},
				{TEXT("service_port"), TEXT("Service port"), 1024, 65535, {}},
				{TEXT("staff_pairing"), TEXT("Staff pairing"), 0, 1, {TEXT("Off"), TEXT("On")}}}},
			{TEXT("p2p_trade"), TEXT("p2p-trade"), TEXT("P2P Trade"), TEXT("uo-p2p-trade"), TEXT("BS_P2P_TRADE_ADDON"), {
				{TEXT("max_distance_m"), TEXT("Distance (m)"), 2, 20, {}},
				{TEXT("timeout_seconds"), TEXT("Timeout (s)"), 10, 300, {}}}},
			{TEXT("uo_respawn"), TEXT("west-field-respawn"), TEXT("UO Respawn Override"), TEXT("uo-creatures-respawn"), TEXT("BS_UO_RESPAWN_OVERRIDE"), {
				{TEXT("creature"), TEXT("Creature"), 0, Roster.Num() - 1, Roster},
				{TEXT("respawn_seconds"), TEXT("Respawn (s)"), 5, 3600, {}}}, true},
			{TEXT("llm_bots"), TEXT("jev-test-players"), TEXT("LLM Bots"), TEXT("llm-test-players"), TEXT("BS_LLM_BOTS_ADDON"), {
				{TEXT("max_bots"), TEXT("Max bots"), 1, 8, {}},
				{TEXT("timeout_seconds"), TEXT("Timeout (s)"), 1, 30, {}},
				{TEXT("confidence_threshold_pct"), TEXT("Confidence (%)"), 50, 99, {}}}, true},
			{TEXT("compact_tracker"), TEXT("compact-tracker"), TEXT("Compact Tracker"), TEXT("quest-tracker"), TEXT("BS_TRACKER_LAYOUT"), {
				{TEXT("max_quests"), TEXT("Quest limit"), 1, 5, {}},
				{TEXT("gap"), TEXT("Spacing"), 0, 12, {}}}},
			{TEXT("mining"), TEXT("profession-mining"), TEXT("Mining"), TEXT("profession-mining"), TEXT("BS_MINING"), ProfessionFields},
			{TEXT("smithing"), TEXT("profession-smithing"), TEXT("Blacksmithing"), TEXT("profession-smithing"), TEXT("BS_SMITHING"), ProfessionFields},
			{TEXT("herbalism"), TEXT("profession-herbalism"), TEXT("Herbalism"), TEXT("profession-herbalism"), TEXT("BS_HERBALISM"), ProfessionFields},
			{TEXT("alchemy"), TEXT("profession-alchemy"), TEXT("Alchemy"), TEXT("profession-alchemy"), TEXT("BS_ALCHEMY"), ProfessionFields},
			{TEXT("woodcutting"), TEXT("profession-woodcutting"), TEXT("Woodcutting"), TEXT("profession-woodcutting"), TEXT("BS_WOODCUTTING"), ProfessionFields},
			{TEXT("carpentry"), TEXT("profession-carpentry"), TEXT("Carpentry"), TEXT("profession-carpentry"), TEXT("BS_CARPENTRY"), ProfessionFields},
			{TEXT("fishing"), TEXT("profession-fishing"), TEXT("Fishing"), TEXT("profession-fishing"), TEXT("BS_FISHING"), ProfessionFields},
			{TEXT("cooking"), TEXT("profession-cooking"), TEXT("Cooking"), TEXT("profession-cooking"), TEXT("BS_COOKING"), ProfessionFields},
			{TEXT("housing"), TEXT("housing"), TEXT("Housing"), TEXT("player-housing"), TEXT("BS_HOUSING_ADDON"), {
				{TEXT("max_visitors"), TEXT("Visitors"), 0, 8, {}},
				{TEXT("max_furniture"), TEXT("Furniture"), 1, 100, {}},
				{TEXT("invitation_seconds"), TEXT("Invitation (s)"), 10, 600, {}},
				{TEXT("allow_direct_visit"), TEXT("Direct visit"), 0, 1, {TEXT("Off"), TEXT("On")}},
				{TEXT("allow_offline_visits"), TEXT("Offline visits"), 0, 1, {TEXT("Off"), TEXT("On")}}
			}, true}
		};
		return All;
	}

	FString Folder() { return FPaths::ProjectDir() / TEXT("../server/plugins"); }
	FString Config() { return FPaths::ProjectSavedDir() / TEXT("Config/bs_addons.json"); }
	FObject Child(const FObject& Obj, const FString& Key)
	{
		const FObject* Found = nullptr;
		return Obj && Obj->TryGetObjectField(Key, Found) ? *Found : nullptr;
	}
	FString String(const FObject& Obj, const FString& Key)
	{
		FString Result;
		if (Obj) Obj->TryGetStringField(Key, Result);
		return Result;
	}
	FObject Read(const FString& Path, FString& Source, bool bOptional)
	{
		Source.Reset();
		if (bOptional && !FPaths::FileExists(Path)) return MakeShared<FJsonObject>();
		FObject Object;
		if (IFileManager::Get().FileSize(*Path) > 262144 || !FFileHelper::LoadFileToString(Source, *Path)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Object)) return nullptr;
		return Object;
	}
	bool Write(const FObject& ConfigObject)
	{
		FString Text;
		if (!FJsonSerializer::Serialize(ConfigObject.ToSharedRef(), TJsonWriterFactory<>::Create(&Text))) return false;
		if (FTCHARToUTF8(*Text).Length() > 262144) return false;
		const FString Path = Config();
		IFileManager& Files = IFileManager::Get();
		Files.MakeDirectory(*FPaths::GetPath(Path), true);
		const FString Temp = Path + FGuid::NewGuid().ToString() + TEXT(".tmp");
		if (FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& Files.Move(*Path, *Temp, true)) return true;
		Files.Delete(*Temp);
		return false;
	}

	// Compare bounded numeric components, including e.g. 1.10.0 after 1.9.0.
	int64 Rank(const FString& Version)
	{
		TArray<FString> Parts;
		Version.ParseIntoArray(Parts, TEXT("."), false);
		if (Parts.Num() != 3) return -1;
		int64 N = 0;
		for (const FString& Part : Parts)
		{
			if (Part.IsEmpty() || Part.Len() > 6 || (Part.Len() > 1 && Part[0] == '0')) return -1;
			for (TCHAR C : Part) if (C < '0' || C > '9') return -1;
			N = N * 1000000 + FCString::Atoi(*Part);
		}
		return N;
	}

	bool GetValues(const FSpec& Spec, const FObject& Settings, TArray<int32>& Values)
	{
		if (!Settings) return false;
		if (Spec.Slot == TEXT("player-housing"))
		{
			// The seven host-only values are part of the same versioned contract.
			double Houses = 0, Duration = 0;
			if (Settings->Values.Num() != 12 || !Settings->HasTypedField<EJson::Number>(TEXT("houses_per_character"))
				|| !Settings->TryGetNumberField(TEXT("houses_per_character"), Houses) || Houses != 1
				|| !Settings->HasTypedField<EJson::Number>(TEXT("extension_seconds"))
				|| !Settings->TryGetNumberField(TEXT("extension_seconds"), Duration)
				|| !FMath::IsWithinInclusive(Duration, 0.0, 604800.0) || Duration != FMath::FloorToDouble(Duration)) return false;
			for (const TCHAR* Key : {TEXT("enabled"), TEXT("allow_extensions"), TEXT("allow_helper_contributions"),
				TEXT("offline_construction"), TEXT("garden_enabled")})
				if (!Settings->HasTypedField<EJson::Boolean>(Key)) return false;
		}
		Values.Reset();
		for (const FAddonField& Field : Spec.Fields)
		{
			int32 Value = -1;
			if (Field.IsFlag())
			{
				bool bOn = false;
				if (!Settings->HasTypedField<EJson::Boolean>(Field.Key) || !Settings->TryGetBoolField(Field.Key, bOn)) return false;
				Value = bOn ? 1 : 0;
			}
			else if (!Field.Choices.IsEmpty()) Value = Field.Choices.IndexOfByKey(String(Settings, Field.Key));
			else
			{
				double N = 0;
				if (!Settings->HasTypedField<EJson::Number>(Field.Key) || !Settings->TryGetNumberField(Field.Key, N)
					|| !FMath::IsWithinInclusive(N, double(Field.Min), double(Field.Max)) || N != FMath::FloorToDouble(N)) return false;
				Value = int32(N);
			}
			if (Value < Field.Min || Value > Field.Max) return false;
			Values.Add(Value);
		}
		return true;
	}

	FObject Verified(const FSpec& Spec, const FObject& Row, const FString& Version, FString Text, const FObject& Package)
	{
		if (!Package || Text.Len() > 16384 || String(Package, TEXT("id")) != Spec.Package ||
			String(Package, TEXT("version")) != Version || String(Package, TEXT("slot")) != Spec.Slot ||
			String(Package, TEXT("api")) != TEXT(">=1.0.0 <2.0.0")) return nullptr;
		if (Spec.Slot == TEXT("player-housing"))
		{
			const TArray<TSharedPtr<FJsonValue>>* Caps = nullptr;
			if (Version != TEXT("1.0.0") || Package->Values.Num() != 10
				|| String(Package, TEXT("authority")) != TEXT("uo") || String(Package, TEXT("target")) != TEXT("combined")
				|| String(Package, TEXT("author")) != TEXT("Broken Sky / Ultimate Odycer")
				|| String(Package, TEXT("apply_mode")) != TEXT("next-start")
				|| !Package->TryGetArrayField(TEXT("capabilities"), Caps) || Caps->Num() != 1
				|| (*Caps)[0]->Type != EJson::String || (*Caps)[0]->AsString() != TEXT("housing.v1")) return nullptr;
		}
		Text.ReplaceInline(TEXT("\r\n"), TEXT("\n"));
		FTCHARToUTF8 Bytes(*Text);
		TArray<uint8> Digest;
		auto Context = IPlatformCrypto::Get().CreateContext();
		if (!Context || !Context->CalcSHA256(MakeArrayView(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()), Digest)
			|| !BytesToHex(Digest.GetData(), Digest.Num()).Equals(String(Row, TEXT("sha256")), ESearchCase::IgnoreCase)) return nullptr;
		FObject Settings = Child(Package, TEXT("settings"));
		TArray<int32> Test;
		return GetValues(Spec, Settings, Test) ? Settings : nullptr;
	}

	FObject Release(const FSpec& Spec, const FObject& Versions, const FString& Version)
	{
		const FObject Row = Child(Versions, Version);
		const FObject Required = Child(Row, TEXT("requires"));
		const FString File = String(Row, TEXT("file"));
		if (Rank(Version) < 0 || !Required || !Required->Values.IsEmpty() || !File.EndsWith(TEXT(".json"))
			|| File.Contains(TEXT("..")) || File.Len() > 128) return nullptr;
		for (TCHAR C : File) if (!FChar::IsAlnum(C) && C != '.' && C != '_' && C != '-') return nullptr;
		FString Text;
		const FObject Package = Read(Folder() / File, Text);
		return Verified(Spec, Row, Version, Text, Package);
	}

	// Never turn a network field into a file path. Each remote row is self-contained.
	FObject InlineSettings(const FSpec& Spec, const FObject& Row, const FString& Version)
	{
		const FString Content = String(Row, TEXT("content"));
		FObject Package;
		if (Content.IsEmpty() || Content.Len() > 16384 || Rank(Version) < 0 ||
			!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Content), Package) || !Package ||
			Package->HasField(TEXT("requires"))) return nullptr;
		return Verified(Spec, Row, Version, Content, Package);
	}

	FObject Installed(const FSpec& Spec, const FObject& Versions, const FString& Version, const FObject& Root)
	{
		const FObject Row = Child(Child(Root, Spec.Id + TEXT("_packages")), Version);
		return Row ? InlineSettings(Spec, Row, Version) : Release(Spec, Versions, Version);
	}

	// Optional metadata. Never execute, translate or follow links from the feed.
	FString Note(const FObject& Row, const TCHAR* Key, bool bFrench)
	{
		const FObject Notes = Child(Row, TEXT("notes"));
		const FObject Language = Child(Notes, bFrench ? TEXT("fr") : TEXT("en"));
		FString Value;
		if (!Language || !Language->HasTypedField<EJson::String>(Key) ||
			!Language->TryGetStringField(Key, Value) || Value.Len() > 100) return {};
		for (TCHAR C : Value)
			if (C < 32 || (C >= 127 && C <= 159) || (C >= 0x200B && C <= 0x206F && (C < 0x2010 || C >= 0x2028))) return {};
		return Value.TrimStartAndEnd();
	}

	FObject ParseFeed(const FString& Text)
	{
		FObject Feed;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Feed) || !Feed) return nullptr;
		double Schema = 0;
		const FObject Packages = Child(Feed, TEXT("packages"));
		if (!Feed->TryGetNumberField(TEXT("schema"), Schema) || Schema != 1 || !Packages ||
			(Packages->Values.Num() != 5 && Packages->Values.Num() != 9 && Packages->Values.Num() != 13 && Packages->Values.Num() != Specs().Num())) return nullptr;
		// Older feeds contain exactly the first five, nine or thirteen packages.
		for (int32 I = 0; I < Packages->Values.Num(); ++I)
		{
			const FSpec& Spec = Specs()[I];
			const FObject Versions = Child(Packages, Spec.Package);
			if (!Versions || !Versions->HasField(TEXT("1.0.0")) || Versions->Values.Num() > 64) return nullptr;
			for (const auto& Pair : Versions->Values)
			{
				const FString Version(*Pair.Key);
				if (!InlineSettings(Spec, Child(Versions, Version), Version)) return nullptr;
			}
		}
		return Packages;
	}

	// Keep only the selected package and one rollback, in the same atomic write as the profile.
	void SelectPackage(const FSpec& Spec, const FObject& Root, const FObject& Download,
		const FString& Version, const FString& Previous)
	{
		const FString Key = Spec.Id + TEXT("_packages");
		const FObject Old = Child(Root, Key);
		const FObject Keep = MakeShared<FJsonObject>();
		if (const FObject Prior = Child(Old, Previous)) Keep->SetObjectField(Previous, Prior);
		const FObject SelectedRow = Download ? Download : Child(Old, Version);
		if (SelectedRow)
		{
			const FObject Stored = MakeShared<FJsonObject>();
			for (const TCHAR* Field : {TEXT("content"), TEXT("sha256")})
				Stored->SetStringField(Field, String(SelectedRow, Field));
			Keep->SetObjectField(Version, Stored);
		}
		if (Keep->Values.IsEmpty()) Root->RemoveField(Key);
		else Root->SetObjectField(Key, Keep);
	}

	// A user edit overrides only that field. New default values travel with future releases.
	FObject Effective(const FSpec& Spec, const FObject& Settings, const FObject& ConfigObject)
	{
		if (!Settings) return nullptr;
		const FObject Overrides = Child(ConfigObject, Spec.Id + TEXT("_overrides"));
		if (Overrides)
		{
			for (const FAddonField& Field : Spec.Fields)
				if (Overrides->HasField(Field.Key)) Settings->SetField(Field.Key, Overrides->TryGetField(Field.Key));
		}
		return Settings;
	}
	TMap<FString,FString> LocalEnvironment;
	bool Locked(const FSpec& Spec)
	{
		const FString Raw = FPlatformMisc::GetEnvironmentVariable(*Spec.Env);
		return !Raw.IsEmpty() && Raw != LocalEnvironment.FindRef(Spec.Env);
	}
	FString Selected(const FSpec& Spec, const FObject& Root)
	{
		const FString Key = Spec.Id + TEXT("_version");
		return Root && Root->HasField(Key) ? String(Root, Key) : TEXT("1.0.0");
	}
}

void FBSDevAddons::ApplyStartupProfile()
{
#if !BS_PUBLIC_BUILD
	using namespace BSLocalAddons;
	if (!FApp::IsGame() || IsRunningDedicatedServer() || IsRunningCommandlet() ||
		!UBSDevSubsystem::IsPanelAllowed() || !FPaths::FileExists(Config())) return;
	FString Source;
	const FObject Root = Read(Config(), Source);
	if (!Root) return;
	const FObject Catalog = Read(Folder() / TEXT("catalog.json"), Source);
	for (const FSpec& Spec : Specs())
	{
		if (Spec.bExternal || Locked(Spec)) continue;
		bool bOn = Spec.Package.StartsWith(TEXT("profession-"));
		Root->TryGetBoolField(Spec.Id, bOn);
		if (!bOn)
		{
			if (Spec.Package.StartsWith(TEXT("profession-")))
			{
				LocalEnvironment.Add(Spec.Env, TEXT("0"));
				FPlatformMisc::SetEnvironmentVar(*Spec.Env, TEXT("0"));
			}
			continue;
		}
		TArray<int32> V;
		const FObject Settings = Installed(Spec, Child(Catalog, Spec.Package), Selected(Spec, Root), Root);
		if (!GetValues(Spec, Effective(Spec, Settings, Root), V)) continue;
		const FString Raw = Spec.Id == TEXT("caldeira")
			? FString::Printf(TEXT("1:1:%d:%s:%d:%d"), V[2], *Spec.Fields[0].Display(V[0]), V[1], V[3])
			: FString::Printf(TEXT("1:%d:%d"), V[0], V[1]);
		LocalEnvironment.Add(Spec.Env, Raw);
		FPlatformMisc::SetEnvironmentVar(*Spec.Env, *Raw);
	}
#endif
}

FBSDevAddons::FBSDevAddons()
{
	Refresh();
}

void FBSDevAddons::Refresh()
{
	using namespace BSLocalAddons;
	const FObject Root = Read(Config(), Snapshot, true);
	const FObject Index = Read(Folder() / TEXT("catalog.json"), Catalogue);
	Entries.Reset();
	bReadable = Root.IsValid() && Index.IsValid();
	for (const FSpec& Spec : Specs())
	{
		FEntry& E = Entries.AddDefaulted_GetRef();
		E.Version = Selected(Spec, Root);
		E.Previous = String(Root, Spec.Id + TEXT("_previous"));
		E.bLocked = Locked(Spec);
		E.bEnabled = Spec.Package.StartsWith(TEXT("profession-"));
		if (Root) Root->TryGetBoolField(Spec.Id, E.bEnabled);
		const FObject Versions = Child(Index, Spec.Package);
		const FObject Settings = Installed(Spec, Versions, E.Version, Root);
		E.bValid = bReadable && GetValues(Spec, Effective(Spec, Settings, Root), E.Values);
		if (!E.bValid || E.bLocked) continue;
		E.bCanRestore = !E.Previous.IsEmpty() && Installed(Spec, Versions, E.Previous, Root).IsValid();
		if (const FObject Online = Child(Remote, Spec.Package))
		{
			for (const auto& Pair : Online->Values)
			{
				const FString V(*Pair.Key);
				if (Rank(V) > Rank(E.Version) && Rank(V) > Rank(E.Latest)) E.Latest = V;
			}
		}
		if (!Versions) continue;
		for (const auto& Pair : Versions->Values)
		{
			const FString Candidate(*Pair.Key);
			if (Rank(Candidate) <= Rank(E.Version) || Rank(Candidate) <= Rank(E.Latest)) continue;
			if (Release(Spec, Versions, Candidate)) E.Latest = Candidate;
			else E.bBlocked = true;
		}
	}
	Message = bReadable ? Localized(TEXT("Check GitHub for updates. Changes apply next launch. Server presets need host setup."))
		: Localized(TEXT("Local catalogue or configuration unavailable. Check server/plugins and the saved profile."));
}

int32 FBSDevAddons::Updates() const
{
	int32 Count = 0;
	for (const FEntry& E : Entries) Count += !E.Latest.IsEmpty();
	return Count;
}

void FBSDevAddons::Cancel()
{
	Editing = INDEX_NONE;
	bRestore = false;
	Plan.Reset();
	ReviewIndex = 0;
	Draft.Reset();
}

void FBSDevAddons::Commit(int32 Toggle)
{
	using namespace BSLocalAddons;
	FString Source, Current;
	const FObject Root = Read(Config(), Source, true);
	const FObject Index = Read(Folder() / TEXT("catalog.json"), Current);
	bool bOK = Root && Index && Snapshot == Source && Catalogue == Current;
	TArray<int32> Targets = Plan;
	if (Editing != INDEX_NONE) Targets.Add(Editing);
	if (Toggle != INDEX_NONE) Targets.Add(Toggle);
	for (int32 I : Targets)
	{
		if (!bOK) break;
		const FSpec& Spec = Specs()[I];
		const FEntry& E = Entries[I];
		const FString Target = Plan.IsEmpty() ? E.Version : (bRestore ? E.Previous : E.Latest);
		const FObject Download = !Plan.IsEmpty() && !bRestore ? Child(Child(Remote, Spec.Package), Target) : nullptr;
		const FObject Settings = Download ? InlineSettings(Spec, Download, Target)
			: Installed(Spec, Child(Index, Spec.Package), Target, Root);
		if (Locked(Spec) || !Settings) { bOK = false; break; }
		if (Toggle == I) Root->SetBoolField(Spec.Id, !E.bEnabled);
		if (Editing == I)
		{
			const FObject Overrides = MakeShared<FJsonObject>();
			TArray<int32> Defaults;
			GetValues(Spec, Settings, Defaults);
			for (int32 J = 0; J < Draft.Num(); ++J)
			{
				if (Draft[J] == Defaults[J]) continue;
				const FAddonField& Field = Spec.Fields[J];
				if (Field.IsFlag()) Overrides->SetBoolField(Field.Key, Draft[J] != 0);
				else if (!Field.Choices.IsEmpty()) Overrides->SetStringField(Field.Key, Field.Display(Draft[J]));
				else Overrides->SetNumberField(Field.Key, Draft[J]);
			}
			Root->SetObjectField(Spec.Id + TEXT("_overrides"), Overrides);
		}
		if (!Plan.IsEmpty())
		{
			SelectPackage(Spec, Root, Download, Target, bRestore ? FString() : E.Version);
			if (bRestore) Root->RemoveField(Spec.Id + TEXT("_previous"));
			else Root->SetStringField(Spec.Id + TEXT("_previous"), E.Version);
		}
		Root->SetStringField(Spec.Id + TEXT("_version"), Target);
		TArray<int32> Check;
		bOK = GetValues(Spec, Effective(Spec, Settings, Root), Check);
	}
	bOK = bOK && !Targets.IsEmpty() && Write(Root);
	Cancel();
	Refresh();
	Message = !bOK ? Localized(TEXT("No changes saved. Check the files and try again."))
		: Targets.Num() == 1 && Specs()[Targets[0]].bExternal ? Localized(TEXT("Server preset saved locally. Apply it separately on the host."))
		: Localized(TEXT("Local profile saved for next launch. Server presets require separate host setup."));
	UE_LOG(LogBrokenSky, Display, TEXT("F1 add-ons: saved=%d count=%d"), bOK, Targets.Num());
}

const TArray<FBSDevAddons::FControl>& FBSDevAddons::Layout(const FBox2f& Area)
{
	using namespace BSLocalAddons;
	Box = Area;
	Controls.Reset();
	const float W = Area.GetSize().X, H = Area.GetSize().Y;
	auto Add = [&](float X, float Y, float Width, FString Label, EAction Action, bool bEnabled = true, int32 I = -1,
		int32 Delta = 0, FString Row = {}, FString Command = {})
	{
		const FVector2f Start = Area.Min + FVector2f(X, Y);
		Controls.Add({FBox2f(Start, Start + FVector2f(Width, 34.f)), Row, Label, bEnabled && !bChecking, Action, I, Delta, Command});
	};
	if (HasDialog())
	{
		const int32 N = Editing == INDEX_NONE ? Plan.Num() : Specs()[Editing].Fields.Num();
		const bool bReview = Editing == INDEX_NONE && !bRestore;
		const float Height = bReview ? 370.f : 158.f + 40.f * N;
		const float X = (W - 540.f) / 2.f, Y = (H - Height) / 2.f;
		Dialog = FBox2f(Area.Min + FVector2f(X,Y), Area.Min + FVector2f(X+540.f,Y+Height));
		if (Editing != INDEX_NONE)
		{
			const auto& Fields = Specs()[Editing].Fields;
			for (int32 I = 0; I < N; ++I)
			{
				const auto& Field = Fields[I];
				const float Top = Y + 64.f + I * 40.f;
				for (int32 Step : {-10, -1, 1, 10})
				{
					if (FMath::Abs(Step) == 10 && Field.Max - Field.Min < 20) continue;
					if (Field.Max == Field.Min) continue;
					const float Offset = Step == -10 ? 184.f : Step == -1 ? 227.f : Step == 1 ? 436.f : 479.f;
					Add(X+Offset, Top, 39.f, FString::Printf(TEXT("%+d"), Step), EAction::Step,
						Step < 0 ? Draft[I] > Field.Min : Draft[I] < Field.Max, I, Step, Field.Label);
				}
			}
		}
		const bool bBatch = bReview && N > 1;
		if (bBatch)
		{
			Add(X+14, Y+Height-50, 106, TEXT("Prev"), EAction::Review, ReviewIndex > 0, -1, -1);
			Add(X+126, Y+Height-50, 94, TEXT("Next"), EAction::Review, ReviewIndex+1 < N, -1, 1);
		}
		Add(X+226.f, Y+Height-50.f, 102.f, TEXT("Cancel"), EAction::Cancel);
		Add(X+334.f, Y+Height-50.f, 192.f, Editing != INDEX_NONE ? TEXT("Save") :
			bBatch ? FString::Printf(TEXT("Confirm all (%d)"), N) : FString(TEXT("Confirm")), EAction::Save);
		return Controls;
	}

	const int32 Count = Updates();
	Add(W-404.f, 2.f, 206.f, bChecking ? TEXT("Checking...") : TEXT("Check updates"), EAction::Check);
	Add(W-188.f, 2.f, 188.f, FString::Printf(TEXT("Update all (%d)"),Count), EAction::All, Count > 0);
	Add(0, 2.f, 170.f, Page == 0 ? TEXT("Professions >") : Page == 1 ? TEXT("Practice >") : Page == 2 ? TEXT("Housing >") : TEXT("< Add-ons"), EAction::Page);
	const float Pitch = (H - 161.f) / Rows();
	for (int32 I = FirstEntry(); I < FirstEntry() + Rows() && I < Entries.Num(); ++I)
	{
		const FEntry& E = Entries[I];
		const FString& Name = Specs()[I].Name;
		const bool bEditable = E.bValid && !E.bLocked;
		const float Top = 51.f + Pitch * (I - FirstEntry() + .5f) - 17.f;
		if (!E.Latest.IsEmpty()) Add(W-347.f, Top, 164.f, TEXT("Update ") + E.Latest, EAction::Update, true, I, 0, Name);
		else if (E.bCanRestore) Add(W-347.f, Top, 164.f, TEXT("Restore ") + E.Previous, EAction::Restore, true, I, 0, Name);
		Add(W-169.f, Top, 42.f, TEXT("Settings"), EAction::Settings, bEditable, I, 0, Name);
		Add(W-113.f, Top, 111.f, E.bEnabled ? TEXT("Disable") : TEXT("Enable"), EAction::Toggle, bEditable, I, 0, Name);
	}
	const float Quarter = (W - 24.f) / 4.f;
	Add(0, H-45.f, Quarter, TEXT("Inspect (F10)"), EAction::Command, true, -1, 0, {}, TEXT("BSDev addons inspect"));
	Add(Quarter+8, H-45.f, Quarter, TEXT("Server config"), EAction::Command, true, -1, 0, {}, TEXT("BSDev addons servers"));
	Add((Quarter+8)*2, H-45.f, Quarter, TEXT("Dungeon test"), EAction::Command, true, -1, 0, {}, TEXT("BSDev record visit dungeon_test"));
	Add((Quarter+8)*3, H-45.f, Quarter, TEXT("Set here"), EAction::Command, true, -1, 0, {}, TEXT("BSDev addons dungeonhere"));
	return Controls;
}

void FBSDevAddons::CheckGitHub()
{
#if !BS_PUBLIC_BUILD
	using namespace BSLocalAddons;
	Remote.Reset();
	Refresh();
	if (!bReadable) return;
	const bool bDemo = FParse::Param(FCommandLine::Get(), TEXT("BSAddonGitHubTest")) &&
		FParse::Param(FCommandLine::Get(), TEXT("Multiprocess")) && FApp::IsUnattended();
	if (FApp::IsUnattended() && !bDemo && !FParse::Param(FCommandLine::Get(), TEXT("BSAddonGitHubLive")))
	{
		Message = Localized(TEXT("Offline test  /  Local catalogue only."));
		return;
	}
	const FString URL = FString(TEXT("https://raw.githubusercontent.com/zedarvates/broken-sky-addons/main/")) +
		(bDemo ? TEXT("tests/demo.json") : TEXT("catalog.json"));
	const auto Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(URL);
	Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	Request->SetVerb(TEXT("GET"));
	Request->SetTimeout(15.f);
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("Cache-Control"), TEXT("no-cache"));
	const auto Buffer = MakeShared<TArray<uint8>, ESPMode::ThreadSafe>();
	const bool bStreaming = Request->SetResponseBodyReceiveStreamDelegateV2(
		FHttpRequestStreamDelegateV2::CreateLambda([Buffer](void* Data, int64& Size)
		{
			if (Size < 0 || Size > 262144 - Buffer->Num()) { Size = 0; return; }
			Buffer->Append(static_cast<const uint8*>(Data), int32(Size));
		}));
	Request->OnProcessRequestComplete().BindLambda([Weak = AsWeak(), Buffer, URL](FHttpRequestPtr, FHttpResponsePtr Response, bool bOK)
	{
		const auto Panel = Weak.Pin();
		if (!Panel) return;
		Panel->bChecking = false;
		if (bOK && Response && Response->GetResponseCode() == 200 && Response->GetEffectiveURL() == URL && !Buffer->IsEmpty())
		{
			const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Buffer->GetData()), Buffer->Num());
			Panel->Remote = BSLocalAddons::ParseFeed(FString(Decoded.Length(), Decoded.Get()));
		}
		Panel->Refresh();
		if (Panel->bReadable)
			Panel->Message = Panel->Remote
				? IsFrench() ? FString::Printf(TEXT("GitHub vérifié à %s  /  Mises à jour disponibles : %d"), *FDateTime::Now().ToString(TEXT("%H:%M:%S")), Panel->Updates()) : FString::Printf(TEXT("GitHub checked at %s  /  %d updates available."), *FDateTime::Now().ToString(TEXT("%H:%M:%S")), Panel->Updates())
				: Localized(TEXT("GitHub unreachable or catalogue rejected. Local packages only. Try again."));
		UE_LOG(LogBrokenSky, Display, TEXT("F1 GitHub: status=%d verified=%d updates=%d"),
			Response ? Response->GetResponseCode() : 0, Panel->Remote.IsValid(), Panel->Updates());
	});
	Message = Localized(TEXT("Checking GitHub..."));
	bChecking = true;
	if (!bStreaming || !Request->ProcessRequest())
	{
		bChecking = false;
		Message = Localized(TEXT("Cannot contact GitHub. Local packages only."));
	}
#endif
}

void FBSDevAddons::Activate(int32 Index)
{
	if (bChecking || !Controls.IsValidIndex(Index) || !Controls[Index].bEnabled) return;
	const FControl& C = Controls[Index];
	const int32 I = C.Entry;
	switch (C.Action)
	{
	case EAction::Page: Page = (Page + 1) % 4; break;
	case EAction::Review:
		if (Plan.IsValidIndex(ReviewIndex + C.Delta)) ReviewIndex += C.Delta;
		break;
	case EAction::Check:
		CheckGitHub();
		break;
	case EAction::All:
		for (int32 J = 0; J < Entries.Num(); ++J) if (!Entries[J].Latest.IsEmpty()) Plan.Add(J);
		break;
	case EAction::Restore:
	case EAction::Update:
		bRestore = C.Action == EAction::Restore;
		Plan.Add(I);
		break;
	case EAction::Settings:
		Editing = I;
		Draft = Entries[I].Values;
		break;
	case EAction::Step:
	{
		const auto& Field = BSLocalAddons::Specs()[Editing].Fields[I];
		Draft[I] = FMath::Clamp(Draft[I] + C.Delta, Field.Min, Field.Max);
		break;
	}
	case EAction::Save: Commit(); break;
	case EAction::Cancel: Cancel(); break;
	case EAction::Toggle: Commit(I); break;
	default: break;
	}
}

void FBSDevAddons::Draw(FBSUIPaint& P, FVector2f Pointer) const
{
	using namespace BSLocalAddons;
	const bool Fr = IsFrench();
	const FLinearColor Gold = P.Style.Color(TEXT("thread.400"));
	const FLinearColor White = P.Style.Color(TEXT("ivory"));
	const FLinearColor Faint = P.Style.Color(TEXT("ivory.soft"));
	const FLinearColor Mint(.30f,.84f,.65f);
	const FLinearColor Dark(.005f,.016f,.05f);
	auto Rect = [&](float X,float Y,float W,float H)
	{
		const FVector2f A = Box.Min + FVector2f(X,Y);
		return FBox2f(A,A+FVector2f(W,H));
	};
	auto Text = [&](const FString& S, FBox2f R, FLinearColor Color, const TCHAR* Font = TEXT("body"), EBSUIAlign Align = EBSUIAlign::Left)
	{
		P.Text(Fr ? FrenchLabel(S) : S, P.Style.Type(Font), R, Color, Align);
	};
	const float W = Box.GetSize().X, H = Box.GetSize().Y;

	const float Pitch = (H-161.f) / Rows();
	for (int32 I = FirstEntry(); I < FirstEntry() + Rows() && I < Entries.Num(); ++I)
	{
		const auto& E = Entries[I];
		const auto& S = Specs()[I];
		const float Y = 51.f + Pitch * (I - FirstEntry()), Mid = Y + Pitch * .5f;
		P.Fill(Rect(0,Y,W,1),P.Style.Color(TEXT("thread.400"),.32f));
		if (!E.Latest.IsEmpty()) P.Fill(Rect(0,Y+1,W,Pitch-1),P.Style.Color(TEXT("thread.400"),.06f));
		const FVector2f Centre = Box.Min + FVector2f(21,Mid);
		P.Round(Centre,17,Dark);
		P.Ring(Centre,16,17,Gold,Gold);
		const auto Stroke = [&](float X,float A,float B,float D)
		{
			P.Line(Centre+FVector2f(X,A),Centre+FVector2f(B,D),1.6f,Gold);
		};
		switch (I)
		{
		case 0:
			Stroke(-9,8,9,8);
			for (int X : {-9,9}) { Stroke(X,8,X,-8); Stroke(X,-8,X*.5f,-8); Stroke(X*.5f,-8,X*.5f,-2); }
			Stroke(-4.5f,-2,4.5f,-2); Stroke(0,3,0,8); break;
		case 1:
			Stroke(-9,-4,9,-4); Stroke(9,-4,4,-9); Stroke(9,4,-9,4); Stroke(-9,4,-4,9); break;
		case 2:
			P.Ring(Centre,8,10,Gold,Gold,.83f); Stroke(-8,-5,-9,-10); Stroke(-8,-5,-3,-6); break;
		case 3:
			P.Outline(FBox2f(Centre-FVector2f(9,5),Centre+FVector2f(9,7)),1.6f,Gold);
			Stroke(0,-5,0,-9); Stroke(-4,0,-4,3); Stroke(4,0,4,3); break;
		default:
			P.Outline(FBox2f(Centre-FVector2f(10,7),Centre+FVector2f(10,7)),1.6f,Gold);
			Stroke(0,-7,0,8); Stroke(-7,-3,-3,-3); Stroke(3,-3,7,-3); break;
		}
		Text(S.Name,Rect(49,Mid-22,W-485,23),White,TEXT("body.bold"));
		Text(E.bValid ? TEXT("v")+E.Version : TEXT("--"),Rect(W-431,Mid-22,80,23),Gold,TEXT("small.bold"));
		FString Info = TEXT("Package unavailable");
		if (E.bLocked) Info = TEXT("Controlled by host environment");
		else if (E.bValid)
		{
			const auto& V = E.Values;
			if (S.Slot == TEXT("player-housing"))
				Info = Fr ? FString::Printf(TEXT("Profil UO  /  %d visiteurs  /  %d meubles"), V[0], V[1])
					: FString::Printf(TEXT("UO preset  /  %d visitors  /  %d furnishings"), V[0], V[1]);
			else switch (I)
			{
			case 0: Info = Fr ? FString::Printf(TEXT("Donjon  /  %s  /  %d min"), *Localized(S.Fields[0].Display(V[0])), V[1]) : FString::Printf(TEXT("Dungeon  /  %s  /  %d min"), *Localized(S.Fields[0].Display(V[0])), V[1]); break;
			case 1: Info = Fr ? FString::Printf(TEXT("Échange  /  %d m  /  %d s"), V[0], V[1]) : FString::Printf(TEXT("Trade  /  %d m  /  %d s"), V[0], V[1]); break;
			case 2: Info = Fr ? FString::Printf(TEXT("Profil UO  /  Retour en %d s"), V[1]) : FString::Printf(TEXT("UO preset  /  Respawn %d s"), V[1]); break;
			case 3: Info = Fr ? FString::Printf(TEXT("Serveur  /  %d bots max."), V[0]) : FString::Printf(TEXT("Server preset  /  %d bots max"), V[0]); break;
			default:
				Info = Fr ? FString::Printf(TEXT("Recette %d  /  Stock %d"), V[0], V[1]) : FString::Printf(TEXT("Recipe %d  /  Stock %d"), V[0], V[1]);
				if (Page == 2) Info += Fr ? TEXT("  /  Local") : TEXT("  /  Local only");
				break;
			case 4: Info = Fr ? FString::Printf(TEXT("Quêtes  /  Limite %d  /  Écart %d"), V[0],V[1]) : FString::Printf(TEXT("Quests  /  Limit %d  /  Gap %d"), V[0],V[1]); break;
			}
		}
		Text(Info,Rect(49,Mid+1,W-401,20),Faint,TEXT("small"));
		if (E.Latest.IsEmpty() && !E.bCanRestore)
		{
			const bool bOK = E.bValid && !E.bLocked && !E.bBlocked;
			Text(E.bLocked ? TEXT("Locked") : E.bBlocked ? TEXT("Update blocked") : bOK ? (Child(Remote, S.Package) ? TEXT("Up to date") : TEXT("Installed")) : TEXT("Unavailable"),
				Rect(W-347,Mid-15,164,30),bOK ? Mint : Faint,TEXT("body"),EBSUIAlign::Centre);
			if (bOK)
			{
				const FVector2f A = Box.Min + FVector2f(W-317,Mid);
				P.Line(A,A+FVector2f(4,4),2,Mint); P.Line(A+FVector2f(4,4),A+FVector2f(11,-5),2,Mint);
			}
		}
	}
	P.Fill(Rect(0,H-110,W,1),P.Style.Color(TEXT("thread.400"),.32f));
	Text(TEXT("Server / realms"),Rect(0,H-95,W,23),Gold,TEXT("label"));
	Text(TEXT("Choose a realm at login. Set here changes the dungeon test destination."),Rect(0,H-72,W,20),Faint,TEXT("small"));

	if (HasDialog())
	{
		P.Fill(Box,FLinearColor(.002f,.004f,.014f,.78f));
		P.Fill(Dialog,Dark);
		P.WindowPanel(Dialog);
		P.WindowHeader(Dialog,Editing != INDEX_NONE ? Localized(Specs()[Editing].Name) + (Fr ? TEXT("  /  Paramètres") : TEXT("  /  Settings"))
			: bRestore ? Localized(TEXT("Restore version"))
			: Fr && Plan.Num() > 1 ? TEXT("Confirmer les mises à jour") : Localized(TEXT("Confirm updates")));
		const FVector2f Offset = Dialog.Min-Box.Min;
		const float X = Offset.X, Y = Offset.Y;
		if (Editing != INDEX_NONE)
		{
			const auto& Fields = Specs()[Editing].Fields;
			for (int32 J = 0; J < Fields.Num(); ++J)
			{
				Text(Fields[J].Label,Rect(X+22,Y+64+40*J,160,34),White);
				Text(Fields[J].Display(Draft[J]),Rect(X+268,Y+64+40*J,166,34),Gold,TEXT("body.bold"),EBSUIAlign::Centre);
			}
		}
		else if (!bRestore && Plan.IsValidIndex(ReviewIndex))
		{
			const int32 I = Plan[ReviewIndex];
			const FEntry& E = Entries[I];
			const FSpec& Spec = Specs()[I];
			const FObject Row = Child(Child(Remote, Spec.Package), E.Latest);
			Text(Spec.Name, Rect(X+24,Y+54,260,28), White, TEXT("body.bold"));
			Text(E.Version + TEXT("  >  ") + E.Latest, Rect(X+282,Y+54,234,28), Gold, TEXT("body.bold"), EBSUIAlign::Right);
			const FString Source = Row ? TEXT("GitHub") : TEXT("Local");
			Text(Fr ? FString::Printf(TEXT("%s   /   %d sur %d"), *Source, ReviewIndex+1, Plan.Num()) : FString::Printf(TEXT("%s   /   %d of %d"), *Source, ReviewIndex+1, Plan.Num()),
				Rect(X+24,Y+80,492,20), Faint, TEXT("small"));
			P.Fill(Rect(X+24,Y+107,492,1), P.Style.Color(TEXT("thread.400"),.35f));
			auto Section = [&](float Top, const TCHAR* Label, const TCHAR* Key)
			{
				Text(Label, Rect(X+24,Y+Top,492,20), Gold, TEXT("label"));
				FString Body = Note(Row, Key, Fr);
				if (Body.IsEmpty() && Fr) Body = Note(Row, Key, false);
				if (Body.IsEmpty()) Body = Fr ? TEXT("Information non fournie pour cette version.") : TEXT("No details provided for this version.");
				const auto& Style = P.Style.Type(TEXT("body"));
				TArray<FString> Lines;
				FBSUIPaint::WrapText(FBSText::Raw(Body), Style.Font, 490.f, P.GetScale(), 3, Lines);
				for (int32 J = 0; J < Lines.Num(); ++J)
					P.Text(FBSText::Raw(Lines[J]), Style, Rect(X+24,Y+Top+21+20*J,492,20), White);
			};
			Section(113, Fr ? TEXT("Modifications") : TEXT("What changed"), TEXT("changes"));
			Section(198, Fr ? TEXT("Apports") : TEXT("Benefits"), TEXT("benefits"));
		}
		else for (int32 J = 0; J < Plan.Num(); ++J)
		{
			const FEntry& E = Entries[Plan[J]];
			Text(Specs()[Plan[J]].Name,Rect(X+24,Y+64+40*J,245,34),White);
			Text(E.Version+TEXT("  >  ")+(bRestore ? E.Previous : E.Latest),Rect(X+270,Y+64+40*J,245,34),Gold,TEXT("body.bold"),EBSUIAlign::Right);
		}
		const bool bServer = Editing != INDEX_NONE ? Specs()[Editing].bExternal : Plan.ContainsByPredicate([](int32 I){return Specs()[I].bExternal;});
		Text(bServer ? TEXT("Local preset only. Apply separately on the server.") : TEXT("Next launch. Existing overrides and activation are preserved."),
			Rect(X+22,Y+Dialog.GetSize().Y-85,500,24),Faint,TEXT("small"));
	}
	for (const FControl& C : Controls)
	{
		const FVector2f Centre = C.Rect.GetCenter();
		const bool bHover = C.bEnabled && C.Rect.IsInside(Pointer);
		if (C.Action == EAction::Toggle)
		{
			const bool bOn = Entries[C.Entry].bEnabled;
			const FLinearColor Color = !C.bEnabled ? Faint : bHover ? White : bOn ? Mint : Gold;
			const FVector2f Left = Centre - FVector2f(40,0), Right = Left + FVector2f(18,0);
			P.Round(Left,10,Color); P.Round(Right,10,Color);
			P.Fill(FBox2f(Left-FVector2f(0,10),Right+FVector2f(0,10)),Color);
			P.Round(Left,8,Dark); P.Round(Right,8,Dark);
			P.Fill(FBox2f(Left-FVector2f(0,8),Right+FVector2f(0,8)),Dark);
			P.Round(bOn ? Right : Left,6,Color);
			Text(C.bEnabled ? (bOn ? TEXT("On") : TEXT("Off")) : TEXT("Locked"),
				FBox2f(C.Rect.Min+FVector2f(48,0),C.Rect.Max+FVector2f(2,0)),Color,Fr ? TEXT("small.bold") : TEXT("body.bold"));
		}
		else if (C.Action == EAction::Settings)
		{
			BSUIPaintButton(P,C.Rect,FString(),Pointer,C.bEnabled,false);
			const FLinearColor Color = !C.bEnabled ? Faint : bHover ? White : Gold;
			P.Ring(Centre,4,8,Color,Color);
			for (int32 J = 0; J < 8; ++J)
			{
				const FVector2f D(FMath::Cos(J*PI/4),FMath::Sin(J*PI/4));
				P.Line(Centre+D*7.f,Centre+D*11.f,4,Color);
			}
		}
		else if (C.Action == EAction::Step)
		{
			// The standard label reserves padding for wide menu buttons and ellipsizes "+10".
			BSUIPaintButton(P,C.Rect,FString(),Pointer,C.bEnabled,false);
			Text(C.Label,C.Rect,C.bEnabled ? White : Faint,TEXT("body.bold"),EBSUIAlign::Centre);
		}
		else
		{
			FString Caption = Fr ? FrenchLabel(C.Label) : C.Label;
			if (Fr)
			{
				if (C.Action == EAction::Update) Caption = TEXT("Mettre à jour ") + Entries[C.Entry].Latest;
				else if (C.Action == EAction::Restore) Caption = TEXT("Restaurer ") + Entries[C.Entry].Previous;
				else if (C.Action == EAction::All) Caption = FString::Printf(TEXT("Tout mettre à jour (%d)"), Updates());
				else if (C.Action == EAction::Save && Plan.Num() > 1)
					Caption = FString::Printf(TEXT("Tout confirmer (%d)"), Plan.Num());
			}
			const bool bPressed = bHover && FSlateApplication::IsInitialized() &&
				FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
			P.Button(C.Rect, Caption, bHover, bPressed, C.bEnabled,
				C.bEnabled && (C.Action == EAction::Save || C.Action == EAction::All), true);
		}
	}
}

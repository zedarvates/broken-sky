#include "BSAccountTitle.h"
#include "BSUISubsystem.h"
#include "BSNetAccount.h"
#include "BSNetCall.h"
#include "BSText.h"
#include "BSNetSettings.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	static FString ServerConfigPath()
	{
		return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("BrokenSky/Data/servers.json"));
	}

	static FString ServerUserPath()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config/bs_servers.json"));
	}

	static void LoadServerRows(TArray<FBSServerRow>& Out, int32& OutSelected, FString& Host, int32& GamePort, int32& LoginPort, int32& QueryPort)
	{
		Out.Reset();
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *ServerUserPath()))
		{
			FFileHelper::LoadFileToString(Text, *ServerConfigPath());
		}
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) return;
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Root->TryGetArrayField(TEXT("servers"), Rows)) return;
		for (const TSharedPtr<FJsonValue>& Value : *Rows)
		{
			const TSharedPtr<FJsonObject>* O = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(O) || !O->IsValid()) continue;
			FBSServerRow R;
			(*O)->TryGetStringField(TEXT("id"), R.Id);
			(*O)->TryGetStringField(TEXT("name"), R.Name);
			(*O)->TryGetStringField(TEXT("host"), R.Host);
			(*O)->TryGetStringField(TEXT("type"), R.Kind);
			(*O)->TryGetStringField(TEXT("accounts_url"), R.AccountsUrl);
			(*O)->TryGetBoolField(TEXT("odycer_login"), R.bOdycerLogin);
			double N = 0;
			if ((*O)->TryGetNumberField(TEXT("game_port"), N)) R.GamePort = static_cast<int32>(N);
			if ((*O)->TryGetNumberField(TEXT("login_port"), N)) R.LoginPort = static_cast<int32>(N);
			if ((*O)->TryGetNumberField(TEXT("query_port"), N)) R.QueryPort = static_cast<int32>(N);
			if (!R.Name.IsEmpty()) Out.Add(MoveTemp(R));
		}
		FString Wanted;
		Root->TryGetStringField(TEXT("selected"), Wanted);
		OutSelected = 0;
		for (int32 I = 0; I < Out.Num(); ++I) if (Out[I].Id == Wanted) { OutSelected = I; break; }
		if (Out.IsValidIndex(OutSelected))
		{
			const FBSServerRow& S = Out[OutSelected];
			Host = S.Host; GamePort = S.GamePort; LoginPort = S.LoginPort; QueryPort = S.QueryPort;
		}
	}

	static void SaveServerRows(const TArray<FBSServerRow>& Rows, int32 Selected)
	{
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("selected"), Rows.IsValidIndex(Selected) ? Rows[Selected].Id : TEXT(""));
		TArray<TSharedPtr<FJsonValue>> Arr;
		for (const FBSServerRow& R : Rows)
		{
			TSharedRef<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetStringField(TEXT("id"), R.Id);
			O->SetStringField(TEXT("name"), R.Name);
			O->SetStringField(TEXT("host"), R.Host);
			O->SetNumberField(TEXT("game_port"), R.GamePort);
			O->SetNumberField(TEXT("login_port"), R.LoginPort);
			O->SetNumberField(TEXT("query_port"), R.QueryPort);
			O->SetStringField(TEXT("type"), R.Kind);
			if (!R.AccountsUrl.IsEmpty()) O->SetStringField(TEXT("accounts_url"), R.AccountsUrl);
			O->SetBoolField(TEXT("odycer_login"), R.bOdycerLogin);
			Arr.Add(MakeShared<FJsonValueObject>(O));
		}
		Root->SetArrayField(TEXT("servers"), Arr);
		FString Out;
		const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Root, W);
		FFileHelper::SaveStringToFile(Out, *ServerUserPath());
	}

	const TCHAR* AccountRefusal(const FString& Why)
	{
		if (Why == TEXT("odycer_unavailable")) return BSLOC("Ultimate Odycer login unavailable. Try again later.");
		if (Why == TEXT("login_refused")) return UBSNetSettings::Get()->bOdycerLogin ? BSLOC("Check your Ultimate Odycer login.") : BSLOC("Check your email and password.");
		if (Why == TEXT("email_invalid")) return BSLOC("Enter a valid email address.");
		if (Why == TEXT("password_invalid")) return BSLOC("Use 8 to 128 characters.");
		if (Why == TEXT("email_unconfirmed")) return BSLOC("Confirm your email with the code.");
		if (Why == TEXT("code_invalid")) return BSLOC("Check the latest code or request another.");
		if (Why == TEXT("mail_failed")) return BSLOC("Could not send mail. Try again.");
		if (Why == TEXT("session_unknown")) return BSLOC("Session ended. Log in again.");
		if (Why == TEXT("realm_banned")) return BSLOC("Access suspended for this hero or account on this realm.");
		if (Why == TEXT("realm_full")) return BSLOC("Realm full. Try again later.");
		if (Why == TEXT("realm_down") || Why == TEXT("realm_unknown")) return BSLOC("Realm offline. Try again later.");
		if (Why == TEXT("hero_online")) return BSLOC("This hero is already in the world.");
		if (Why == TEXT("hero_unknown")) return BSLOC("Hero not found. Refresh the list.");
		if (Why == TEXT("name_taken")) return BSLOC("That name is taken.");
		if (Why == TEXT("name_short") || Why == TEXT("name_long")) return BSLOC("Use 3 to 12 letters.");
		if (Why == TEXT("name_letters")) return BSLOC("Use letters from one alphabet.");
		if (Why == TEXT("name_refused")) return BSLOC("Choose another name.");
		if (Why == TEXT("too_many_heroes")) return BSLOC("Hero limit reached on this realm.");
		if (Why == TEXT("identity_refused")) return BSLOC("Change your hero and try again.");
		if (Why == TEXT("bad_request")) return BSLOC("Request failed. Try again.");
		return BSLOC("Cannot reach the service. Try again.");
	}

	void ForgetTitleField(FString& Value)
	{
		if (!Value.IsEmpty())
		{
			FMemory::Memzero(Value.GetCharArray().GetData(), Value.Len() * sizeof(TCHAR));
		}
		Value.Empty();
	}

	bool ReadTitleHero(const FJsonObject& Row, FBSAccountHero& Hero)
	{
		FString Race, Sex, ClassId;
		if (!Row.TryGetNumberField(TEXT("id"), Hero.Id) || Hero.Id <= 0 ||
			!Row.TryGetStringField(TEXT("name"), Hero.Choice.Name) || Hero.Choice.Name.IsEmpty() ||
			!Row.TryGetStringField(TEXT("race"), Race) || !Row.TryGetStringField(TEXT("sex"), Sex) ||
			!Row.TryGetStringField(TEXT("class"), ClassId) || !Row.TryGetNumberField(TEXT("level"), Hero.Level) ||
			!Row.TryGetBoolField(TEXT("online"), Hero.bOnline) || Race.IsEmpty() || Race.Len() > 64 ||
			ClassId.IsEmpty() || ClassId.Len() > 64 || (Sex != TEXT("male") && Sex != TEXT("female")))
		{
			return false;
		}
		Hero.Choice.RaceId = FName(*Race);
		Hero.Choice.bFemale = Sex == TEXT("female");
		Hero.Choice.ClassId = FName(*ClassId);
		// The current roster contract gives race, sex and class. If a service also sends the starting look,
		// only the four known places can be previewed. The local slot is never its source.
		const TSharedPtr<FJsonObject>* Look = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Pieces = nullptr;
		if (Row.TryGetObjectField(TEXT("look"), Look) && Look->IsValid() &&
			(*Look)->TryGetArrayField(TEXT("pieces"), Pieces) && Pieces->Num() == 4)
		{
			for (const TSharedPtr<FJsonValue>& Piece : *Pieces)
			{
				FString Id;
				if (!Piece.IsValid() || !Piece->TryGetString(Id) || Id.Len() > 64) return false;
				Hero.Choice.StartPieces.Add(FName(*Id));
			}
		}
		return true;
	}
}

FString FBSAccountTitle::Message(double Now) const
{
	if (RetryAt > Now)
	{
		return BSFMT("Too many tries. Wait {Seconds} s.", { TEXT("Seconds"), FMath::CeilToInt(RetryAt - Now) });
	}
	if (bBusy) return BSLOC("Connecting...");
	if (bChecking || CheckAt > 0.) return BSLOC("Checking name...");
	return Notice;
}

void UBSUISubsystem::ClearTitleSecrets()
{
	ForgetTitleField(Model.TitlePassword);
	ForgetTitleField(Model.Account.Code);
}

void UBSUISubsystem::StartAccountTitle()
{
	UBSNetAccount* Account = UBSNetAccount::Get(this);
	if (Account && Account->HasService() && !Model.bTitleLoggedIn)
	{
		Model.TitleAccount.Empty();
		Model.bTitleAccountUntouched = false;
		Model.Account.DefaultChoice = Model.TitleChoice;
		AccountPage(EBSAccountPage::Login);
		if (Account->IsLoggedIn())
		{
			CallAccount(EBSAccountCall::Realms);
		}
		else if (!bCheckedLaunchTerms)
		{
			bCheckedLaunchTerms = true;
			Model.Account.bLaunchTerms = Model.Account.bReadingTerms = Model.Account.bTermsRequired = true;
			CallAccount(EBSAccountCall::Terms);
		}
	}
}

void UBSUISubsystem::AccountPage(EBSAccountPage Page)
{
	++AccountRequest;
	FBSAccountTitle& A = Model.Account;
	if (Page != EBSAccountPage::Confirm)
	{
		ClearTitleSecrets();
	}
	if (A.Page == EBSAccountPage::Heroes || Page == EBSAccountPage::Heroes)
	{
		Model.TitleChoice = A.DefaultChoice;
	}
	if (Page == EBSAccountPage::Login || Page == EBSAccountPage::Local)
	{
		const double RetryAt = A.RetryAt;
		const FBSUIHeroChoice DefaultChoice = A.DefaultChoice;
		A = FBSAccountTitle();
		A.DefaultChoice = DefaultChoice;
		if (Page == EBSAccountPage::Login) A.RetryAt = RetryAt;
	}
	A.Page = Page;
	A.Notice.Empty();
	A.bJoining = A.bBusy = A.bError = A.bChecking = A.bFree = false;
	A.CheckAt = 0.;
	Model.TitlePage = 0;
	Model.TitleField = A.TwoFields() && !A.HasCode() && !Model.TitleAccount.IsEmpty() ? 1 : 0;
	if (Model.bTitleLoggedIn != (Page == EBSAccountPage::Heroes))
	{
		Model.TitleChanged = Model.Now;
	}
	Model.bTitleLoggedIn = Page == EBSAccountPage::Heroes;
}

void UBSUISubsystem::SetTitleName(const FString& Name)
{
	FBSAccountTitle& A = Model.Account;
	if (A.Active())
	{
		if (A.bBusy || Model.TitlePage != 1 || Name == Model.TitleChoice.Name)
		{
			return;
		}
		++AccountRequest; // An older answer cannot approve a different spelling.
		A.bFree = A.bChecking = A.bError = false;
		A.Notice.Empty();
		A.CheckAt = Name.IsEmpty() ? 0. : Model.Now + 0.35;
	}
	Model.TitleChoice.Name = Name;
	Model.bTitleNameUntouched = false;
}

void UBSUISubsystem::AccountAction(EBSAccountAction Action, int32 Row)
{
	using Page = EBSAccountPage;
	using Call = EBSAccountCall;
	using Act = EBSAccountAction;
	FBSAccountTitle& A = Model.Account;
	UBSNetAccount* Net = UBSNetAccount::Get(this);
	const bool bServerAction = (Action == Act::Servers || A.Page == Page::Servers);
	if (!Model.bTitle || A.bBusy || Model.bSettingsOpen)
	{
		return;
	}
	if (!bServerAction && (!A.Active() || !Net))
	{
		return;
	}
	if (A.bReadingTerms)
	{
		if (Action == Act::Decline)
		{
			if (A.bTermsRequired)
			{
				Net->Logout();
				AccountPage(Page::Login);
			}
			else A.bReadingTerms = false;
		}
		else if (Action == Act::Accept && A.bTermsRequired && !A.TermsRevision.IsEmpty() && A.bLaunchTerms)
		{
			A.PendingTerms = A.TermsRevision;
			A.bLaunchTerms = A.bReadingTerms = A.bTermsRequired = false;
		}
		else if (Action == Act::Accept && A.bTermsRequired && !A.TermsRevision.IsEmpty() && Net->IsLoggedIn())
		{
			CallAccount(Call::Accept);
		}
		else if (Action == Act::Refresh) CallAccount(Call::Terms);
		return;
	}
	if (Action == Act::Terms && A.Page == Page::Login)
	{
		A.PendingTerms.Reset();
		A.bReadingTerms = true;
		CallAccount(Call::Terms);
		return;
	}
	PlaySound(TEXT("click"));
	if (Action == Act::Back)
	{
		if (Model.TitlePage == 1)
		{
			SetTitlePage(0);
		}
		else if (A.Page == Page::Servers)
		{
			Model.TitleAccount = A.ServerReturnAccount;
			Model.bTitleAccountUntouched = A.bServerReturnAccountUntouched;
			AccountPage((Net && Net->HasService()) ? Page::Login : Page::Local);
		}
		else if (A.Page == Page::Heroes && A.Realms.Num() > 1)
		{
			AccountPage(Page::Realms);
			CallAccount(Call::Realms);
		}
		else
		{
			Net->Logout();
			AccountPage(Page::Login);
		}
		return;
	}
	if (Action == Act::Servers && (A.Page == Page::Login || A.Page == Page::Local))
	{
		A.ServerReturnAccount = Model.TitleAccount;
		A.bServerReturnAccountUntouched = Model.bTitleAccountUntouched;
		Model.bTitleAccountUntouched = false;
		LoadServerRows(A.Servers, A.Server, A.ServerHost, A.ServerPort, A.ServerLoginPort, A.ServerQueryPort);
		AccountPage(Page::Servers);
		Model.TitleAccount = A.ServerHost;
		Model.TitlePassword = FString::Printf(TEXT("%d,%d,%d"), A.ServerPort, A.ServerLoginPort, A.ServerQueryPort);
		Model.TitleField = 0;
		A.Notice = BSLOC("Pick a server or edit host and ports, then connect.");
		A.bError = false;
		return;
	}
	if (A.Page == Page::Servers)
	{
		if (Action == Act::Move && A.Servers.Num())
		{
			A.Server = FMath::Clamp(A.Server + Row, 0, A.Servers.Num() - 1);
			const FBSServerRow& S = A.Servers[A.Server];
			A.ServerHost = S.Host; A.ServerPort = S.GamePort; A.ServerLoginPort = S.LoginPort; A.ServerQueryPort = S.QueryPort;
			Model.TitleAccount = A.ServerHost;
			Model.TitlePassword = FString::Printf(TEXT("%d,%d,%d"), A.ServerPort, A.ServerLoginPort, A.ServerQueryPort);
			return;
		}
		if (Action == Act::Choose && A.Servers.IsValidIndex(Row))
		{
			A.Server = Row;
			const FBSServerRow& S = A.Servers[A.Server];
			A.ServerHost = S.Host; A.ServerPort = S.GamePort; A.ServerLoginPort = S.LoginPort; A.ServerQueryPort = S.QueryPort;
			Model.TitleAccount = A.ServerHost;
			Model.TitlePassword = FString::Printf(TEXT("%d,%d,%d"), A.ServerPort, A.ServerLoginPort, A.ServerQueryPort);
			A.Notice = BSLOC("Server selected. Edit host/ports if needed, then Connect.");
			A.bError = false;
			return;
		}
		if (Action == Act::ConnectServer || Action == Act::Submit)
		{
			// Apply manual edits (field 0 = host, field 1 = "game,login,query").
			A.ServerHost = Model.TitleAccount.TrimStartAndEnd();
			TArray<FString> Parts;
			Model.TitlePassword.ParseIntoArray(Parts, TEXT(","), true);
			if (Parts.IsValidIndex(0)) A.ServerPort = FCString::Atoi(*Parts[0]);
			if (Parts.IsValidIndex(1)) A.ServerLoginPort = FCString::Atoi(*Parts[1]);
			if (Parts.IsValidIndex(2)) A.ServerQueryPort = FCString::Atoi(*Parts[2]);
			if (A.ServerHost.IsEmpty()) { A.Notice = BSLOC("Enter a server host or IP."); A.bError = true; return; }
			if (A.ServerPort <= 0) A.ServerPort = 7777;
			if (A.Servers.IsValidIndex(A.Server))
			{
				FBSServerRow& S = A.Servers[A.Server];
				S.Host = A.ServerHost; S.GamePort = A.ServerPort; S.LoginPort = A.ServerLoginPort; S.QueryPort = A.ServerQueryPort;
			}
			SaveServerRows(A.Servers, A.Server);
			A.bJoining = true;
			if (Net) { Net->Logout(); }
			if (APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr)
			{
				const FString Url = FString::Printf(TEXT("%s:%d"), *A.ServerHost, A.ServerPort);
				UE_LOG(LogTemp, Display, TEXT("BSAccount: direct connect to %s"), *Url);
				PC->ClientTravel(Url, TRAVEL_Absolute);
			}
			return;
		}
		if (Action == Act::Refresh)
		{
			LoadServerRows(A.Servers, A.Server, A.ServerHost, A.ServerPort, A.ServerLoginPort, A.ServerQueryPort);
			A.Notice = BSLOC("Server list reloaded.");
			A.bError = false;
			return;
		}
		return;
	}
	if (Action == Act::Solo && A.Page == Page::Login)
	{
		Net->Logout();
		AccountPage(Page::Local);
		Model.TitleAccount.Empty();
		TitleLogin();
		return;
	}
	if (Action == Act::Register || Action == Act::Forgot)
	{
		A.PendingTerms.Reset();
		if (UBSNetSettings::Get()->bOdycerLogin) return;
		AccountPage(Action == Act::Register ? Page::Register : Page::Forgot);
		return;
	}
	if (Action == Act::Move)
	{
		if (A.Page == Page::Realms && A.Realms.Num())
		{
			A.Realm = FMath::Clamp(A.Realm + Row, 0, A.Realms.Num() - 1);
			return;
		}
		if (A.Page != Page::Heroes || A.Heroes.IsEmpty() || Model.TitlePage != 0) return;
		Row = FMath::Clamp(A.Selected + Row, 0, A.Heroes.Num() - 1);
		Action = Act::Choose;
	}
	if (A.Page == Page::Heroes && Action == Act::Choose && A.Heroes.IsValidIndex(Row))
	{
		A.Selected = Row;
		Model.TitleChoice = A.Heroes[Row].Choice;
		A.Notice.Empty();
		return;
	}
	if (Model.Now < A.RetryAt) return;
	if (Action == Act::Refresh || A.Page == Page::Retry)
	{
		CallAccount(A.Page == Page::Heroes ? Call::Heroes : Call::Realms);
		return;
	}
	if (A.Page == Page::Realms)
	{
		if (Action == Act::Submit) Row = A.Realm;
		if (A.Realms.IsValidIndex(Row))
		{
			A.Realm = Row;
			CallAccount(Call::Heroes);
		}
		return;
	}
	if (A.Page == Page::Heroes)
	{
		if (Model.TitlePage == 1)
		{
			if (A.bFree) CallAccount(Call::Create);
			else if (!A.bChecking && !Model.TitleChoice.Name.IsEmpty()) CallAccount(Call::Name);
		}
		else if (Action == Act::NewHero || A.Heroes.IsEmpty())
		{
			if (A.CanCreate()) SetTitlePage(1);
		}
		else if (A.Heroes.IsValidIndex(A.Selected))
		{
			CallAccount(Call::Enter);
		}
		return;
	}
	Model.TitleAccount.TrimStartAndEndInline();
	if (Action == Act::Resend && A.HasCode())
	{
		ForgetTitleField(A.Code);
		CallAccount(A.Page == Page::Confirm ? Call::Resend : Call::RequestReset);
		return;
	}
	if (A.HasCode() && A.Code.Len() != 6)
	{
		A.Notice = BSLOC("Enter all six digits.");
		A.bError = true;
		Model.TitleField = 0;
		return;
	}
	switch (A.Page)
	{
	case Page::Register: CallAccount(Call::Register); break;
	case Page::Confirm: CallAccount(Call::Confirm); break;
	case Page::Forgot: CallAccount(Call::RequestReset); break;
	case Page::Reset: CallAccount(Call::Reset); break;
	case Page::Login: CallAccount(Call::Login); break;
	default: break;
	}
}

void UBSUISubsystem::CallAccount(EBSAccountCall Call)
{
	using Op = EBSAccountCall;
	FBSAccountTitle& A = Model.Account;
	UBSNetAccount* Net = UBSNetAccount::Get(this);
	if (!Net || A.bBusy || !A.Active()) return;
	A.bChecking = Call == Op::Name;
	A.bBusy = !A.bChecking;
	A.CheckAt = 0.;
	A.bError = false;
	A.Notice.Empty();
	const TWeakObjectPtr<UBSUISubsystem> Weak(this);
	const auto Current = [Weak, Serial = ++AccountRequest]()
	{
		const UBSUISubsystem* UI = Weak.Get();
		return UI && UI->AccountRequest == Serial && UI->Model.bTitle && UI->Model.Account.Active();
	};
	auto Done = [Weak, Current, Call](const FBSNetAnswer& Answer)
	{
		if (UBSUISubsystem* UI = Weak.Get(); UI && Current())
		{
			UI->AccountReply(Call, Answer);
		}
	};
	if (Call == Op::Enter)
	{
		Net->Enter(A.Heroes[A.Selected].Id, MoveTemp(Done), Current);
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	const TCHAR* Route = nullptr;
	switch (Call)
	{
	case Op::Terms:
		A.TermsText.Reset();
		A.TermsRevision.Reset();
		A.TermsEdition.Reset();
		Body->SetStringField(TEXT("language"), FBSText::GetLanguage());
		Route = TEXT("/terms");
		break;
	case Op::Accept:
		Body->SetStringField(TEXT("revision"), A.TermsRevision);
		Route = TEXT("/terms/accept");
		break;
	case Op::Login:
		Body->SetStringField(TEXT("kind"), UBSNetSettings::Get()->bOdycerLogin ? TEXT("odycer") : TEXT("email"));
		Route = TEXT("/login");
		break;
	case Op::Register: Route = TEXT("/register"); break;
	case Op::Confirm: Route = TEXT("/confirm"); break;
	case Op::RequestReset: Route = TEXT("/reset/request"); break;
	case Op::Reset: Route = TEXT("/reset"); break;
	case Op::Resend: Route = TEXT("/resend"); break;
	case Op::Realms: Route = TEXT("/realms"); break;
	case Op::Heroes: Route = TEXT("/heroes"); break;
	case Op::Name: Route = TEXT("/name"); break;
	case Op::Create: Route = TEXT("/heroes/create"); break;
	default: return;
	}
	if (Call == Op::Name || Call == Op::Create || Call == Op::Heroes)
	{
		Body->SetNumberField(TEXT("realm"), A.Realms[A.Realm].Id);
		if (Call != Op::Heroes)
		{
			Body->SetStringField(TEXT("name"), Model.TitleChoice.Name);
		}
		if (Call == Op::Create)
		{
			const FBSUIHeroChoice& Choice = Model.TitleChoice;
			const TSharedRef<FJsonObject> Identity = MakeShared<FJsonObject>();
			Identity->SetStringField(TEXT("race"), Choice.RaceId.ToString());
			Identity->SetStringField(TEXT("sex"), Choice.bFemale ? TEXT("female") : TEXT("male"));
			Identity->SetStringField(TEXT("class"), Choice.ClassId.ToString());
			const TSharedRef<FJsonObject> Look = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> Pieces;
			for (FName Piece : Choice.StartPieces)
			{
				Pieces.Add(MakeShared<FJsonValueString>(Piece.ToString()));
			}
			Look->SetArrayField(TEXT("pieces"), Pieces);
			Identity->SetObjectField(TEXT("look"), Look);
			Body->SetObjectField(TEXT("identity"), Identity);
		}
	}
	else if (Call != Op::Realms && Call != Op::Terms && Call != Op::Accept)
	{
		Body->SetStringField(Call == Op::Login && UBSNetSettings::Get()->bOdycerLogin ? TEXT("username") : TEXT("email"), Model.TitleAccount);
		if (Call != Op::Resend && Call != Op::RequestReset)
		{
			Body->SetStringField(TEXT("password"), Model.TitlePassword);
		}
		if (Call == Op::Confirm || Call == Op::Reset)
		{
			Body->SetStringField(TEXT("code"), A.Code);
			ForgetTitleField(A.Code);
		}
	}
	Net->Ask(Route, Body, MoveTemp(Done), Current);
}

void UBSUISubsystem::AccountReply(EBSAccountCall Call, const FBSNetAnswer& Answer)
{
	using Page = EBSAccountPage;
	using Op = EBSAccountCall;
	FBSAccountTitle& A = Model.Account;
	UBSNetAccount* Net = UBSNetAccount::Get(this);
	A.bBusy = A.bChecking = false;
	if (!Net) return;
	auto Refused = [&](const FString& Why)
	{
		if (Why == TEXT("session_unknown"))
		{
			Net->Logout();
			AccountPage(Page::Login);
		}
		else if ((Call == Op::Realms || Call == Op::Heroes) && !A.IsList())
		{
			AccountPage(Page::Retry);
		}
		else if (Call == Op::Login && Why == TEXT("email_unconfirmed"))
		{
			AccountPage(Page::Confirm);
		}
		else if (Call == Op::Login || Call == Op::Register || Call == Op::Reset)
		{
			ClearTitleSecrets();
			Model.TitleField = Why == TEXT("email_invalid") || A.HasCode() ? 0 : 1;
		}
		if (Call == Op::Name || (Call == Op::Create && Why.StartsWith(TEXT("name_"))))
		{
			A.bFree = false;
		}
		if (Why == TEXT("too_fast"))
		{
			const int64 Seconds = FMath::Clamp<int64>(Answer.Int(TEXT("retry_after")), 0, 86400);
			A.RetryAt = Model.Now + Seconds;
			A.Notice = Seconds ? BSLOC("Try again.") : BSLOC("Wait a moment before you ask again.");
		}
		else
		{
			A.Notice = AccountRefusal(Why);
		}
		A.bError = Why != TEXT("email_unconfirmed");
	};
	if (!Answer.bOk || !Answer.Body.IsValid())
	{
		A.PendingTerms.Reset();
		if (Answer.Why == TEXT("terms_required") && Net->IsLoggedIn() && Call != Op::Terms)
		{
			// A new edition may appear even between choosing a hero and asking for a ticket.
			AccountPage(Page::Login);
			A.bTermsRequired = A.bReadingTerms = true;
			CallAccount(Op::Terms);
			return;
		}
		if (A.bReadingTerms && Answer.Why != TEXT("session_unknown"))
		{
			A.bError = true;
			A.TermsRevision.Reset();
			return;
		}
		Refused(Answer.Why);
		return;
	}
	switch (Call)
	{
	case Op::Terms:
		A.TermsText = Answer.Text(TEXT("text"));
		A.TermsEdition = Answer.Text(TEXT("edition"));
		A.TermsRevision = Answer.Text(TEXT("revision"));
		A.bError = A.TermsText.TrimStartAndEnd().IsEmpty() || A.TermsText.Len() > 16384
			|| A.TermsEdition.IsEmpty() || A.TermsEdition.Len() > 32 || A.TermsRevision.Len() != 64;
		if (A.bError) A.TermsRevision.Reset();
		if (!A.bError && A.bLaunchTerms && GConfig)
		{
			// A display preference only. The server independently checks every account.
			FString Seen;
			if (GConfig->GetString(TEXT("BrokenSky.Title"), TEXT("SeenEdition"), Seen, GGameUserSettingsIni)
				&& Seen == A.TermsRevision)
			{
				A.bLaunchTerms = A.bReadingTerms = A.bTermsRequired = false;
			}
		}
		break;
	case Op::Accept:
		if (Answer.Text(TEXT("revision")) != A.TermsRevision)
		{
			A.bError = true;
			A.TermsRevision.Reset();
			return;
		}
		if (GConfig)
		{
			GConfig->SetString(TEXT("BrokenSky.Title"), TEXT("SeenEdition"), *A.TermsRevision, GGameUserSettingsIni);
			GConfig->Flush(false, GGameUserSettingsIni);
		}
		A.bReadingTerms = A.bTermsRequired = false;
		CallAccount(Op::Realms);
		break;
	case Op::Login:
	case Op::Confirm:
		ClearTitleSecrets();
		if (!Net->IsLoggedIn())
		{
			AccountPage(Page::Login);
			Refused(TEXT("bad_request"));
			return;
		}
		Model.TitleAccount.Empty();
		if (Call == Op::Login && !A.PendingTerms.IsEmpty())
		{
			A.TermsRevision = MoveTemp(A.PendingTerms);
			A.bReadingTerms = A.bTermsRequired = true;
			CallAccount(Op::Accept);
			return;
		}
		CallAccount(Op::Realms);
		break;
	case Op::Register:
	case Op::RequestReset:
	case Op::Resend:
		AccountPage(Call == Op::RequestReset ? Page::Reset : Page::Confirm);
		A.Notice = BSLOC("Check your mail for the next step.");
		break;
	case Op::Reset:
		AccountPage(Page::Login);
		A.Notice = BSLOC("Password changed. Log in again.");
		break;
	case Op::Realms:
	case Op::Heroes:
	{
		const bool bRealms = Call == Op::Realms;
		const int64 Sessions = Answer.Int(TEXT("odycer_sessions"), -2);
		auto ShowOdycer = [&]()
		{
			if (!UBSNetSettings::Get()->bOdycerLogin) return;
			if (Sessions == -1) A.Notice = BSLOC("Ultimate Odycer status unavailable.");
			else if (Sessions >= 0 && Sessions <= MAX_int32)
				A.Notice = BSFMT("Ultimate Odycer: {Count} active sessions", { TEXT("Count"), static_cast<int32>(Sessions) });
		};
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Answer.Body->TryGetArrayField(bRealms ? TEXT("realms") : TEXT("heroes"), Rows))
		{
			Refused(TEXT("bad_request"));
			return;
		}
		TArray<FBSRealmRow> Realms;
		TArray<FBSAccountHero> Heroes;
		for (const TSharedPtr<FJsonValue>& Value : *Rows)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			if (!Value.IsValid() || !Value->TryGetObject(Row) || !Row->IsValid()) continue;
			if (bRealms)
			{
				FBSRealmRow Realm;
				if ((*Row)->TryGetNumberField(TEXT("id"), Realm.Id) && (*Row)->TryGetStringField(TEXT("name"), Realm.Name)
					&& (*Row)->TryGetBoolField(TEXT("up"), Realm.bUp) && (*Row)->TryGetNumberField(TEXT("players"), Realm.Players)
					&& (*Row)->TryGetNumberField(TEXT("limit"), Realm.Limit) && (*Row)->TryGetNumberField(TEXT("my_heroes"), Realm.Mine))
				{
					Realms.Add(MoveTemp(Realm));
				}
			}
			else
			{
				FBSAccountHero Hero;
				if (ReadTitleHero(**Row, Hero) && GetClassOrder().Contains(Hero.Choice.ClassId))
				{
					if (Hero.Choice.StartPieces.Num()) RepairStartPieces(Hero.Choice);
					Heroes.Add(MoveTemp(Hero));
				}
			}
		}
		if (Realms.Num() + Heroes.Num() != Rows->Num())
		{
			Refused(TEXT("bad_request"));
			return;
		}
		if (bRealms)
		{
			if (Realms.IsEmpty())
			{
				Refused(TEXT("realm_down"));
				return;
			}
			A.Realms = MoveTemp(Realms);
			A.Realm = 0;
			if (A.Realms.Num() == 1)
			{
				CallAccount(Op::Heroes);
			}
			else
			{
				AccountPage(Page::Realms);
				ShowOdycer();
			}
		}
		else
		{
			const int64 Was = A.Heroes.IsValidIndex(A.Selected) ? A.Heroes[A.Selected].Id : 0;
			AccountPage(Page::Heroes);
			A.Heroes = MoveTemp(Heroes);
			A.Most = static_cast<int32>(Answer.Int(TEXT("most")));
			A.Selected = A.Heroes.IndexOfByPredicate([Was](const FBSAccountHero& Hero) { return Hero.Id == Was; });
			if (!A.Heroes.IsEmpty())
			{
				A.Selected = FMath::Max(0, A.Selected);
				Model.TitleChoice = A.Heroes[A.Selected].Choice;
			}
			const FBSRealmRow& Realm = A.Realms[A.Realm];
			if (!Realm.bUp) Refused(TEXT("realm_down"));
			else if (Realm.Players >= Realm.Limit) Refused(TEXT("realm_full"));
			else if (!A.CanCreate()) Refused(TEXT("too_many_heroes"));
			else ShowOdycer();
		}
		break;
	}
	case Op::Name:
		Answer.Body->TryGetBoolField(TEXT("free"), A.bFree);
		A.Notice = A.bFree ? BSLOC("Name available.") : BSLOC("That name is taken.");
		A.bError = !A.bFree;
		break;
	case Op::Create:
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		FBSAccountHero Hero;
		if (!Answer.Body->TryGetObjectField(TEXT("hero"), Row) || !Row->IsValid() || !ReadTitleHero(**Row, Hero))
		{
			Refused(TEXT("bad_request"));
			return;
		}
		// Once the name is reserved, retry entry from the roster, never repeat creation.
		Hero.Choice.StartPieces = Model.TitleChoice.StartPieces;
		AccountPage(Page::Heroes);
		A.Selected = A.Heroes.Add(MoveTemp(Hero));
		Model.TitleChoice = A.Heroes[A.Selected].Choice;
		CallAccount(Op::Enter);
		break;
	}
	case Op::Enter:
		if (Answer.Text(TEXT("ticket")).IsEmpty() || Answer.Text(TEXT("address")).IsEmpty())
		{
			Refused(TEXT("bad_request"));
			return;
		}
		A.bJoining = A.bBusy = true; // UBSNetAccount travels now. The existing connection window handles BSJoin.
		break;
	}
}

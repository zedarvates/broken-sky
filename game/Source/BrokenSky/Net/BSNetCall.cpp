#include "BSNetCall.h"
#include "BrokenSky.h"
#include "Async/Async.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

int64 FBSNetAnswer::Int(const TCHAR* Field, int64 Else) const
{
	double Value = 0.0;
	return Body.IsValid() && Body->TryGetNumberField(Field, Value) && FMath::IsFinite(Value) && FMath::Abs(Value) < 9.0e15 ? static_cast<int64>(Value) : Else;
}

FString FBSNetAnswer::Text(const TCHAR* Field) const
{
	FString Value;
	return Body.IsValid() && Body->TryGetStringField(Field, Value) ? Value : FString();
}

bool FBSNetCall::IsCode(const FString& Word)
{
	static const TCHAR* Codes[] = { TEXT("bad_request"), TEXT("too_fast"), TEXT("unavailable"), TEXT("login_refused"),
		TEXT("email_invalid"), TEXT("password_invalid"), TEXT("email_unconfirmed"), TEXT("mail_failed"), TEXT("code_invalid"), TEXT("test_logins_off"), TEXT("session_unknown"), TEXT("realm_unknown"),
		TEXT("name_taken"), TEXT("name_short"), TEXT("name_long"), TEXT("name_letters"), TEXT("name_refused"), TEXT("too_many_heroes"), TEXT("identity_refused"), TEXT("hero_unknown"), TEXT("hero_online"),
		TEXT("ip_restricted"), TEXT("realm_banned"), TEXT("admin_denied"), TEXT("account_unknown"), TEXT("already_banned"), TEXT("ban_unknown"),
		TEXT("realm_full"), TEXT("realm_down"), TEXT("realm_refused"), TEXT("realm_replaced"), TEXT("ticket_unknown"), TEXT("ticket_used"), TEXT("ticket_old"), TEXT("wrong_realm"), TEXT("version_old"),
		TEXT("not_here"), TEXT("no_ticket"), TEXT("hero_refused"), TEXT("odycer_unavailable"), TEXT("terms_required"),
		TEXT("guild_name_taken"), TEXT("guild_name_invalid"), TEXT("guild_unknown"), TEXT("guild_full"),
		TEXT("not_in_guild"), TEXT("already_in_guild"), TEXT("no_permission") };
	for (const TCHAR* Code : Codes)
	{
		if (Word.Equals(Code, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

void FBSNetCall::Post(int32 Port, const TCHAR* Route, const TSharedRef<FJsonObject>& Body, TFunction<void(const FBSNetAnswer&)> Done, float TimeoutSeconds, const FString& Origin, bool bRequireHttpSuccess)
{
	// (The number only tells this call's answer from another's; the service gives it back.)
	static int32 LastAsk = 0;
	const int32 Ask = ++LastAsk;
	Body->SetNumberField(TEXT("ask"), Ask);
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(Body, Writer);

	const TSharedRef<IHttpRequest> Request = FHttpModule::Get().CreateRequest();
	Request->SetVerb(TEXT("POST"));
	Request->SetURL(Origin.IsEmpty() ? FString::Printf(TEXT("http://127.0.0.1:%d%s"), Port, Route) : Origin + Route);
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json; charset=utf-8"));
	Request->SetTimeout(TimeoutSeconds);
	Request->SetContentAsString(Text);
	auto Deliver = [Ask, bRequireHttpSuccess, Done = MoveTemp(Done)](FHttpResponsePtr Response, bool bWell)
	{
		FBSNetAnswer Answer;
		// A health check must not mistake an HTTP failure carrying an ok body for a live service.
		if (bWell && Response.IsValid() && (!bRequireHttpSuccess || (Response->GetResponseCode() >= 200 && Response->GetResponseCode() < 300)))
		{
			TSharedPtr<FJsonObject> Read;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
			double Back = 0.0;
			if (FJsonSerializer::Deserialize(Reader, Read) && Read.IsValid() && Read->TryGetNumberField(TEXT("ask"), Back) && Back == Ask)
			{
				Answer.bCame = true;
				Answer.Body = Read;
				Read->TryGetBoolField(TEXT("ok"), Answer.bOk);
				if (!Answer.bOk && (!Read->TryGetStringField(TEXT("why"), Answer.Why) || !IsCode(Answer.Why)))
				{
					Answer.Why = TEXT("bad_request");
				}
			}
		}
		Done(Answer);
	};

	// The initial roster can arrive while BeginPlay is blocked loading the zone.
	// Finish HTTP on receipt so that a stalled frame cannot expire a completed
	// transfer. Keep JSON handling and the caller's lifetime on the game thread.
	if (Origin.IsEmpty() && FCString::Strcmp(Route, TEXT("/uo/heroes")) == 0)
	{
		Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
		Request->OnProcessRequestComplete().BindLambda(
			[Deliver = MoveTemp(Deliver)](FHttpRequestPtr, FHttpResponsePtr Response, bool bWell) mutable
			{
				AsyncTask(ENamedThreads::GameThread, [Deliver = MoveTemp(Deliver), Response = MoveTemp(Response), bWell]()
				{
					Deliver(Response, bWell);
				});
			});
	}
	else
	{
		Request->OnProcessRequestComplete().BindLambda(
			[Deliver = MoveTemp(Deliver)](FHttpRequestPtr, FHttpResponsePtr Response, bool bWell)
			{
				Deliver(Response, bWell);
			});
	}
	Request->ProcessRequest();
}

void FBSNetCall::Flush()
{
	FHttpModule::Get().GetHttpManager().Flush(EHttpFlushReason::Default);
}

TSharedPtr<FJsonObject> FBSNetCall::ReadCallerFile(const FString& Path)
{
	FString Text;
	TSharedPtr<FJsonObject> Read;
	return FFileHelper::LoadFileToString(Text, *Path) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Read) ? Read : nullptr;
}

int32 FBSNetCall::GetPort()
{
	int32 Port = 7700;
	FParse::Value(FCommandLine::Get(), TEXT("-BSAccountsPort="), Port);
	return FMath::Clamp(Port, 1, 65535);
}

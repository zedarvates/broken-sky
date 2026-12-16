#pragma once

#include "Net/BSOdycerIsolation.h"
#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BSChatTypes.h"
#include "BSChatSubsystem.generated.h"

/** Chat tuning, as text in Config/DefaultGame.ini under [/Script/BrokenSky.BSChatSettings]. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "The Broken Sky: chat"))
class BROKENSKY_API UBSChatSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static const UBSChatSettings* Get() { return GetDefault<UBSChatSettings>(); }

	/** How many messages the history keeps; older ones fall off. */
	UPROPERTY(EditAnywhere, Config, Category = "Chat", meta = (ClampMin = "10"))
	int32 HistorySize = 200;

	/** Say and Emote are heard this far from the speaker. */
	UPROPERTY(EditAnywhere, Config, Category = "Chat", meta = (ClampMin = "0", Units = "cm"))
	float SayRadius = 2500.f;

	/** Write every message the player hears to LogBrokenSky (for tests). */
	UPROPERTY(EditAnywhere, Config, Category = "Chat")
	bool bLogMessages = false;

	virtual FName GetCategoryName() const override { return TEXT("Game"); }
};

/**
 * The chat window's model: channels say, zone, guild, party, whisper, system and emote; a bounded history;
 * one delegate the interface binds to. Nothing here writes the lines: AI players (BSAIPlayerSubsystem),
 * NPCs and the player post them. Say and Emote are heard only near the speaker; what is not heard is not kept.
 */
UCLASS()
class BROKENSKY_API UBSChatSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override
	{
		return !BSIsOdycerClient() && Super::ShouldCreateSubsystem(Outer);
	}

	static UBSChatSubsystem* Get(const UObject* WorldContext);

	/**
	 * Post a message. Id, Time and WorldSeconds are filled in here. Returns false if nobody hears it:
	 * a say or an emote further from the listener than the say radius (or with no place at all).
	 */
	UFUNCTION(BlueprintCallable, Category = "Chat")
	bool Post(const FBSChatMessage& Draft);

	/** A line from a hero. Location is where the hero stands; say and emote need it. */
	bool PostFrom(const FBSHeroIdentity& Sender, EBSChatChannel Channel, const FString& Text, const FVector* Location = nullptr, int32 AIPlayerId = -1, const FString& Recipient = FString());

	/** A line of the system channel: "Saelis has come online." */
	UFUNCTION(BlueprintCallable, Category = "Chat")
	void PostSystem(const FString& Text);

	/** What the person typed. A whisper names its recipient. */
	UFUNCTION(BlueprintCallable, Category = "Chat")
	void PostFromPlayer(EBSChatChannel Channel, const FString& Text, const FString& Recipient = TEXT(""));

	/** An emote the person typed ("/e dances"): Words without his name. Single player: "Saelis dances" in his chat;
	 *  online the server sends it to the players near him (BSNetChat). */
	void PostEmoteFromPlayer(const FString& Words);

	/** An emote of the list ("/wave"): OwnLine is what his own chat says in single player ("You wave."); online the
	 *  server sends the emote by its command word to the players near him, each told it in his own words. Target and
	 *  TargetName: whom it is aimed at, if anyone, and the name his target's frame shows. */
	void PostEmoteCommandFromPlayer(FName Command, const FString& OwnLine, const AActor* Target, const FString& TargetName);

	/** The history, oldest first. */
	UFUNCTION(BlueprintPure, Category = "Chat")
	const TArray<FBSChatMessage>& GetHistory() const { return History; }

	/** The newest Count messages, oldest first; only of Channel if bOnlyChannel. */
	UFUNCTION(BlueprintCallable, Category = "Chat")
	void GetRecent(int32 Count, TArray<FBSChatMessage>& OutMessages, bool bOnlyChannel = false, EBSChatChannel Channel = EBSChatChannel::Say) const;

	UFUNCTION(BlueprintCallable, Category = "Chat")
	void ClearHistory();

	/** "[Zone] [Saelis]: text", the way the chat window shows a line. */
	UFUNCTION(BlueprintPure, Category = "Chat")
	static FString FormatLine(const FBSChatMessage& Message);

	UFUNCTION(BlueprintPure, Category = "Chat")
	static FString ChannelName(EBSChatChannel Channel);

	/** Write the newest Count messages to LogBrokenSky (0: the whole history). */
	void DumpToLog(int32 Count = 0) const;

	/** Write every message the player hears to LogBrokenSky from now on (tests); starts as the settings say. */
	void SetLogMessages(bool bOn) { bLogMessages = bOn; bLogChosen = true; }

	/** Where say is heard from. The player's hero unless a test fixed it. */
	bool GetListenerLocation(FVector& OutLocation) const;

	/** Who the player is, for whispers and the guild channel. */
	FBSHeroIdentity GetPlayerIdentity() const;

	/** Messages taken and messages nobody heard since the start (or the last ClearHistory). */
	int32 GetHeardCount() const { return HeardCount; }
	int32 GetUnheardCount() const { return UnheardCount; }

	/** The interface binds here: fires once for every message the player hears. */
	UPROPERTY(BlueprintAssignable, Category = "Chat")
	FBSChatMessageEvent OnMessage;

private:
	UPROPERTY(Transient)
	TArray<FBSChatMessage> History;

	int32 NextId = 1;
	bool bLogMessages = false;
	bool bLogChosen = false;
	int32 HeardCount = 0;
	int32 UnheardCount = 0;
};

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "BSGameState.generated.h"

/**
 * The world's state every player shares (online, stage 1): the realm's name. The players of a realm are the engine's
 * own list (PlayerArray); each one's hero is on his ABSPlayerState. In single player it is there and says nothing.
 * (Until 9 Dec 2026 it also carried the server's word on the modular heroes, armour-002's; lane gear's swap made them
 * the only heroes and took the switch away, so lane online dropped the word.)
 */
UCLASS()
class BROKENSKY_API ABSGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	/** The realm's name as the server was started with (-BSRealm=<name>); "Local" without it. Empty in single player. */
	UPROPERTY(Replicated)
	FString RealmName;

	virtual void PostInitializeComponents() override;

	/** Zero keeps the original number of blocks and the original spacing. */
	int32 TrackerQuestLimit() const { return TrackerLayout ? 1 + (TrackerLayout - 1) / GapCount : MAX_int32; }
	float TrackerGap() const { return TrackerLayout ? static_cast<float>((TrackerLayout - 1) % GapCount) : 10.f; }

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/**
	 * A joined client's reading of the server's clock, right again soon after a long frame.
	 * The server tells its time ten times a second, and the engine's client takes the middle of some 250 words. But a
	 * frame longer than 0.4 s (a join's loading, a hitch) is counted as 0.4 s by the client's world: from then on the
	 * server is the rest further ahead, and the engine's middle finds that only over half a minute. Cooldowns, cast
	 * bars, the circles on the ground and the patrols' riders were that late (14 Dec 2026: up to 3.7 s at a time while
	 * a joined player's world loads). Here the middle begins anew once enough words in a row say otherwise. Further
	 * ahead: three words, for a word can only come late, never early. Further back: ten, for a line that is slow for
	 * a moment looks the same as a server that stood still.
	 * (The offset is kept in double: the engine's float has steps of 0.06 s on a server that has run for two weeks.)
	 */
	virtual double GetServerWorldTimeSeconds() const override;
	virtual void OnRep_ReplicatedWorldTimeSecondsDouble() override;

	/** How often the clock was read anew on this client: what is shown by it (his cooldowns) is set right then. */
	int32 GetClockReadings() const { return ClockReadings; }

private:
	// One replicated byte keeps both settings together, including on a late join.
	static constexpr int32 GapCount = 13;

	UPROPERTY(ReplicatedUsing=OnRep_TrackerLayout)
	uint8 TrackerLayout = 0;

	UFUNCTION()
	void OnRep_TrackerLayout();

	/** One word of the server's, the last of its frame: how far the server's time is ahead of this world's. */
	void TakeClockWord(double Ahead);

	/** The offset shown, the sum and the number of the words its middle is of. */
	double ClockAhead = 0.0;
	double ClockSum = 0.0;
	int32 ClockWords = 0;
	/** Words in a row that are all further ahead, or all further back, than the middle. */
	double ClockApartSum = 0.0;
	int32 ClockApart = 0;
	/** The newest word waits until a word of another frame comes: after a long frame those that waited come together,
	 *  and only the last of them is of now. */
	double ClockWaiting = 0.0;
	uint64 ClockFrame = 0;
	bool bClockWaits = false;
	int32 ClockReadings = 0;
};

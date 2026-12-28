#pragma once

// No engine state here. The mode samples the key edges once per frame.
namespace BSWestInput
{
enum class EAction { None, Interact, Loot, Harvest };

constexpr EAction Resolve(bool F, bool E, bool Busy, bool Drop, bool Resource, bool Contact)
{
    if (Busy) return EAction::None;
    if (E) return EAction::Interact;
    if (!F) return EAction::None;
    if (Drop) return EAction::Loot;
    if (Resource) return EAction::Harvest;
    return Contact ? EAction::Interact : EAction::None;
}

// A Slate double click replaces the second down. A drag, refresh or different
// target cannot convert the first selection into an action on a new stack.
struct FSelection
{
    int Row = -1;
    constexpr void Clear() { Row = -1; }
    constexpr void Select(int Index) { Row = Index; }
    constexpr bool Take(int Index, bool Ready)
    {
        const bool Match = Ready && Index >= 0 && Index == Row;
        Clear();
        return Match;
    }
};

// One key edge may cross the asynchronous stock read exactly once.
struct FHarvest
{
    int Recipe = -1;
    constexpr bool Take(bool Open, bool Synced, int Nearby)
    {
        const bool Start = Recipe >= 0 && Open && Synced && Recipe == Nearby;
        Recipe = -1;
        return Start;
    }
};

// Reserve known instance positions first. Fill any holes only on pass two.
// The server owns quantities and capacity. These are display cells only.
constexpr int Place(int* Cells, int Count, int Row, int Preferred, bool Fill)
{
    if (Preferred >= 0 && Preferred < Count && Cells[Preferred] == -1)
    {
        Cells[Preferred] = Row;
        return Preferred;
    }
    if (Fill)
        for (int I = 0; I < Count; ++I)
            if (Cells[I] == -1) { Cells[I] = Row; return I; }
    return -1;
}

constexpr int PageSize = 48;
constexpr int DisplayCells(int Used)
{
    return (Used > 0 ? 1 + (Used - 1) / PageSize : 1) * PageSize;
}

// Fractions of the free space, independent of resolution and UI density.
struct FPose
{
    float X = .5f, Y = .5f, Zoom = 1.f;
    static constexpr float Fraction(float Start, float Room)
    {
        return Room <= 0.f ? .5f : Start <= 0.f ? 0.f : Start >= Room ? 1.f : Start / Room;
    }
    constexpr void Move(float Left, float Top, float Width, float Height)
    {
        X = Fraction(Left, Width);
        Y = Fraction(Top, Height);
    }
    constexpr bool Valid() const
    {
        return X >= 0.f && X <= 1.f && Y >= 0.f && Y <= 1.f && Zoom >= .65f && Zoom <= 1.5f;
    }
};
}

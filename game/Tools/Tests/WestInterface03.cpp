// Standalone C++20. Compile with /Zs or -fsyntax-only. No engine, save or account.
#include "../../Source/BrokenSky/UI/BSWestInput.h"

using namespace BSWestInput;

#if !defined(BS03_STORAGE)
static_assert(Resolve(true, true, false, true, true, true) == EAction::Interact);
static_assert(Resolve(false, true, false, false, false, false) == EAction::Interact);
static_assert(Resolve(true, false, false, true, true, true) == EAction::Loot);
static_assert(Resolve(true, false, false, false, true, true) == EAction::Harvest);
static_assert(Resolve(true, false, false, false, false, true) == EAction::Interact);
static_assert(Resolve(true, false, false, false, false, false) == EAction::None);
static_assert(Resolve(false, false, false, true, true, true) == EAction::None);
static_assert(Resolve(true, true, true, true, true, true) == EAction::None);

constexpr bool Clicks()
{
    FSelection Click;
    if (Click.Take(3,true)) return false; // no preceding down
    Click.Select(3);
    if (Click.Row != 3 || !Click.Take(3,true) || Click.Take(3,true)) return false;
    Click.Select(3);
    if (Click.Take(4,true) || Click.Take(3,true)) return false;
    Click.Select(3);
    if (Click.Take(3,false) || Click.Take(3,true)) return false;
    Click.Select(3);
    Click.Clear(); // refresh, drag, panel switch
    return !Click.Take(3,true) && !Click.Take(-1,true);
}
static_assert(Clicks());

constexpr bool HarvestRead()
{
    FHarvest Ready{0}, Closed{8}, Moved{2}, Failed{10};
    return Ready.Take(true,true,0) && !Ready.Take(true,true,0) &&
        !Closed.Take(false,true,8) && !Closed.Take(true,true,8) &&
        !Moved.Take(true,true,1) && !Moved.Take(true,true,2) &&
        !Failed.Take(true,false,10) && !Failed.Take(true,true,10);
}
static_assert(HarvestRead());
#endif

#if !defined(BS03_GESTURES)
static_assert(DisplayCells(0) == 48 && DisplayCells(48) == 48);
static_assert(DisplayCells(49) == 96 && DisplayCells(96) == 96 && DisplayCells(97) == 144);
constexpr bool FullAndReopen()
{
    int Cells[48]{};
    for (int& Cell : Cells) Cell = -1;
    for (int I=0; I<48; ++I)
        if (Place(Cells,48,I,-1,true) != I) return false;
    if (Place(Cells,48,48,9,true) != -1) return false;
    for (int I=0; I<48; ++I) if (Cells[I] != I) return false;

    // Swap first and last. On reopen the wire rows arrive in reverse order.
    int Saved[48]{};
    for (int I=0; I<48; ++I) Saved[Cells[I]] = I;
    Saved[0] = 47;
    Saved[47] = 0;
    for (int& Cell : Cells) Cell = -1;
    for (int Row=0; Row<48; ++Row)
    {
        const int Instance = 47-Row;
        if (Instance == 9) continue; // removed while closed
        if (Place(Cells,48,Row,Saved[Instance],false) != Saved[Instance]) return false;
    }
    if (Place(Cells,48,38,47,false) != -1 || Place(Cells,48,38,48,false) != -1) return false;
    return Place(Cells,48,38,-1,true) == 9 && Cells[0] == 0 && Cells[47] == 47 && Cells[3] == 44;
}
static_assert(FullAndReopen());

constexpr bool Layout()
{
    FPose Smith, Alchemy, OtherHero;
    Smith.Zoom=1.25f;
    Smith.Move(60,40,120,160);
    Alchemy.Move(400,-50,120,160);
    const FPose Reopened=Smith;
    return Reopened.Valid() && Reopened.X*240 == 120 && Reopened.Y*200 == 50 &&
        Reopened.Zoom==1.25f && Alchemy.X==1 && Alchemy.Y==0 && OtherHero.Zoom==1 &&
        !FPose{1.1f,0,1}.Valid() && !FPose{0,0,0}.Valid() && !FPose{0,0,10}.Valid();
}
static_assert(Layout());
#endif

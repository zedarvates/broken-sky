#pragma once

class ABSOdycerMode;
class APlayerController;
struct FBSNetAnswer;

struct FBSOdycerMending
{
    static bool Tick(ABSOdycerMode& Mode, APlayerController& PC, bool bFree, double Now);
private:
    static void Receive(ABSOdycerMode& Mode, const FBSNetAnswer& Reply);
};

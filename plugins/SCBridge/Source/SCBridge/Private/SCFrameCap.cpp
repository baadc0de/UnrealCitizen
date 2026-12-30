// The player's frame cap: the rule, the wait and the console command (SCFrameCap.h).
#include "SCFrameCap.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "SCViewerSettings.h"
#include "Stats/ThreadIdleStats.h"

int32 SCFrameCap::Effective(const FState& State)
{
    if (State.bUnattended || State.bLoading || State.EngineLimit > 0 || State.bEngineExplicit) return 0;
    return FMath::Max(State.Setting, 0);
}

double SCFrameCap::NextDue(double Due, double Now, double Period)
{
    return (Now > Due + Period ? Now : Due) + Period;
}

int32 SCFrameCap::Following(int32 Setting)
{
    for (const int32 Choice : {30, 60, 120})
        if (Choice > Setting) return Choice;
    return 0;
}

void SCFrameCap::Wait(bool bLoading)
{
    static IConsoleVariable* const MaxFPS = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS"));
    static double Due = 0;
    FState State;
    State.Setting = USCViewerSettings::Get()->FrameCap;
    State.EngineLimit = MaxFPS ? MaxFPS->GetFloat() : 0.f;
    // The engine's settings write the limit with the priority it has, or with Scalability's when nobody set it.
    State.bEngineExplicit = MaxFPS && (uint32(MaxFPS->GetFlags()) & uint32(ECVF_SetByMask)) > uint32(ECVF_SetByGameSetting);
    State.bUnattended = GIsEditor || IsRunningCommandlet() || FApp::IsUnattended() || !FApp::CanEverRender() ||
                        FApp::IsBenchmarking() || FApp::UseFixedTimeStep();
    State.bLoading = bLoading;
    const int32 Cap = Effective(State);
    if (Cap <= 0) { Due = 0; return; }
    if (FPlatformTime::Seconds() < Due)
    {
        UE::Stats::FThreadIdleStats::FScopeIdle Idle; // not counted as the game thread's work
        for (double Left = Due - FPlatformTime::Seconds(); Left > 0; Left = Due - FPlatformTime::Seconds())
            FPlatformProcess::SleepNoStats(Left > 0.003 ? float(Left - 0.002) : 0.f); // sleep, then yield for the last bit
    }
    Due = NextDue(Due, FPlatformTime::Seconds(), 1. / Cap);
}

static FAutoConsoleCommand GSCFrameCap(
    TEXT("sc.FrameCap"), TEXT("sc.FrameCap [<frames per second>|0]: the player's frame cap, saved; 0 = none. t.MaxFPS outranks it."),
    FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) {
        USCViewerSettings* Settings = USCViewerSettings::Get();
        if (Args.Num())
        {
            Settings->FrameCap = FMath::Max(FCString::Atoi(*Args[0]), 0);
            Settings->Save();
        }
        UE_LOG(LogTemp, Display, TEXT("FRAME_CAP fps=%d"), Settings->FrameCap);
    }));

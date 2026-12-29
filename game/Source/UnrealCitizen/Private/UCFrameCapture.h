#pragma once

#include "CoreMinimal.h"
#include "DynamicRHI.h"
#include "RenderTimer.h"
#include "UnrealClient.h"

struct FUCFrameTimes
{
    double WallMs, GameMs, RenderMs, GpuMs;

    static double WallInterval(double Now, double& Previous)
    {
        const double Ms = Previous > 0 ? (Now - Previous) * 1000 : 0;
        Previous = Now;
        return Ms;
    }

    static FUCFrameTimes Read(double WallMs)
    {
        return {WallMs, FPlatformTime::ToMilliseconds64(GGameThreadTime), FPlatformTime::ToMilliseconds64(GRenderThreadTime),
                GDynamicRHI ? FPlatformTime::ToMilliseconds64(RHIGetGPUFrameCycles(0)) : 0};
    }

    static constexpr const TCHAR* CsvHeader = TEXT("tick,wall_ms,game_ms,render_ms,gpu_ms,root_us,stream_us,settling,motion_t\n");

    void Append(FString& Csv, int64 Tick, double RootUs, double StreamUs, bool bSettling, double MotionS) const
    {
        Csv += FString::Printf(TEXT("%lld,%.3f,%.3f,%.3f,%.3f,%.2f,%.2f,%d,%.4f\n"),
                              Tick, WallMs, GameMs, RenderMs, GpuMs, RootUs, StreamUs, int32(bSettling), MotionS);
    }
};

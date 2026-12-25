// The state log's file (WP-H1): NDJSON, begun anew at each start and when it is full. Tests: SCBridge.Rpc.StateLog.
#pragma once
#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

/** NDJSON file rotated by size: Path, Path.1 ... Path.(Files-1) (".ndjson" kept last). */
class FSCStateLog
{
public:
    FString Path;
    int64 MaxBytes = 64ll << 20;
    int32 Files = 4;

    /** Begins a new file; the one that is there (the previous run's) becomes .1. When it, or one behind it, cannot be moved because
     *  somebody reads it, it is continued instead. False, and nothing is changed, when it cannot be written: somebody else is writing it
     *  (another session of this process, another process), or reads it without letting others write. */
    bool Open()
    {
        IFileManager& Manager = IFileManager::Get();
        Manager.MakeDirectory(*FPaths::GetPath(Path), true);
        const uint32 Continue = FILEWRITE_Append | FILEWRITE_AllowRead | FILEWRITE_EvenIfReadOnly | FILEWRITE_Silent;
        bool bNew = true;
        Ar.Reset();
        if (Manager.FileExists(*Path))
        {
            Ar.Reset(Manager.CreateFileWriter(*Path, Continue)); // (that it can be moved does not say it is free: Linux moves an open file)
            if (!Ar) return false;
            Ar.Reset();
            bNew = Rotate();
        }
        Ar.Reset(Manager.CreateFileWriter(*Path, bNew ? FILEWRITE_AllowRead : Continue));
        Written = 0;
        return Ar.IsValid();
    }
    void Write(const FString& Line)
    {
        if (!Ar) return;
        const FTCHARToUTF8 Utf8(*Line);
        if (Written > 0 && Written + Utf8.Length() + 1 > MaxBytes) Open(); // (continued: tried again after as much more)
        if (!Ar) return;
        Ar->Serialize(const_cast<ANSICHAR*>(Utf8.Get()), Utf8.Length());
        char NewLine = '\n';
        Ar->Serialize(&NewLine, 1);
        Ar->Flush(); // a crash keeps every record before it
        Written += Utf8.Length() + 1;
    }
    void Close() { Ar.Reset(); }

private:
    FString Numbered(int32 N) const
    {
        return FPaths::Combine(FPaths::GetPath(Path), FString::Printf(TEXT("%s.%d.%s"), *FPaths::GetBaseFilename(Path), N, *FPaths::GetExtension(Path)));
    }
    /** Every file one number up, the last one dropped. False, with the newest file where it was, when it or another cannot be moved. (The
     *  last one can be gone then too: a file makes room before the next one is moved to its place.) */
    bool Rotate() const
    {
        IFileManager& Manager = IFileManager::Get();
        auto Move = [&Manager](const FString& To, const FString& From) { // tried once
            Manager.Delete(*To, false, true, true); // (Manager.Move would leave a read-only one there, and fail)
            return Manager.Move(*To, *From, true, true, false, true);
        };
        // The newest file goes aside first: when it cannot, the ones behind it stay too.
        const FString Aside = Path + TEXT(".rotating");
        if (!Move(Aside, Path)) return false;
        bool bMoved = true;
        for (int32 N = Files - 2; N >= 1 && bMoved; --N)
            if (Manager.FileExists(*Numbered(N))) bMoved = Move(Numbered(N + 1), Numbered(N));
        if (bMoved && Files > 1) bMoved = Move(Numbered(1), Aside);
        else if (bMoved) Manager.Delete(*Aside, false, true, true);
        if (!bMoved) Move(Path, Aside);
        return bMoved;
    }
    TUniquePtr<FArchive> Ar;
    int64 Written = 0; // since the file was begun, or could not be
};

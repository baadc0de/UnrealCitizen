#pragma once
#include "CoreMinimal.h"

/** Export-root-relative, case-preserving read-only package. No importer opens files directly. */
class SCBRIDGE_API FSCPackageSource
{
public:
    virtual ~FSCPackageSource() = default;
    virtual bool Exists(const FString& Path) const = 0;
    virtual bool ReadBytes(const FString& Path, TArray<uint8>& Out, FString& Error) const = 0;
    virtual TArray<FString> ListFiles(const FString& Prefix = TEXT("")) const = 0;
    /** Content identity for immutable packages. Empty when a source cannot vouch for its inputs. */
    virtual FString ContentId() const { return {}; }
    // Reject absolute paths, traversal, drive prefixes and embedded NULs; accept slash/backslash.
    static bool Normalize(const FString& Path, FString& Out);
};

class SCBRIDGE_API FSCFolderPackageSource final : public FSCPackageSource
{
public:
    explicit FSCFolderPackageSource(const FString& InRoot);
    bool Exists(const FString& Path) const override;
    bool ReadBytes(const FString& Path, TArray<uint8>& Out, FString& Error) const override;
    TArray<FString> ListFiles(const FString& Prefix = TEXT("")) const override;
private:
    FString Root;
    bool Resolve(const FString& Path, FString& Out) const;
};

/** A package's bytes, read-only: an array, or memory another owner releases (the archive library's blob, adopted
 *  without a copy: a rest-stop package is 13 GB, PIPE-4). A handle: copies share the bytes, a move leaves the source
 *  empty, and an adopted buffer's release runs exactly once, when the last handle goes (on that handle's thread). */
class SCBRIDGE_API FSCPackageBytes
{
public:
    FSCPackageBytes() = default;
    FSCPackageBytes(TArray64<uint8>&& InBytes) : Storage(MakeShared<FStorage, ESPMode::ThreadSafe>())
    {
        Storage->Array = MoveTemp(InBytes);
        Storage->Data = Storage->Array.GetData();
        Storage->Size = Storage->Array.Num();
    }
    FSCPackageBytes(TArray<uint8>&& InBytes) : FSCPackageBytes(TArray64<uint8>(MoveTemp(InBytes))) {}
    /** Data[0, Size) stays valid until Release runs; Release frees it (and runs even for an empty buffer). */
    static FSCPackageBytes Adopt(const uint8* Data, int64 Size, TUniqueFunction<void()>&& Release)
    {
        FSCPackageBytes Bytes;
        Bytes.Storage = MakeShared<FStorage, ESPMode::ThreadSafe>();
        Bytes.Storage->Data = Data;
        Bytes.Storage->Size = Size;
        Bytes.Storage->Release = MoveTemp(Release);
        return Bytes;
    }
    FSCPackageBytes(const FSCPackageBytes&) = default;
    FSCPackageBytes& operator=(const FSCPackageBytes&) = default;
    FSCPackageBytes(FSCPackageBytes&& Other) : Storage(MoveTemp(Other.Storage)) { Other.Storage.Reset(); }
    FSCPackageBytes& operator=(FSCPackageBytes&& Other)
    {
        if (this != &Other)
        {
            Storage = MoveTemp(Other.Storage);
            Other.Storage.Reset();
        }
        return *this;
    }
    const uint8* GetData() const { return Storage ? Storage->Data : nullptr; }
    int64 Num() const { return Storage ? Storage->Size : 0; }
    bool IsEmpty() const { return Num() == 0; }
    uint8 operator[](int64 Index) const { return Storage->Data[Index]; }
    void Reset() { Storage.Reset(); }

private:
    struct FStorage
    {
        TArray64<uint8> Array;
        const uint8* Data = nullptr;
        int64 Size = 0;
        TUniqueFunction<void()> Release;
        ~FStorage()
        {
            if (Release) Release();
        }
    };
    TSharedPtr<FStorage, ESPMode::ThreadSafe> Storage;
};

/** Holds the uncompressed tar bytes (its own array, or the archive library's blob until this source goes); indexes
 *  USTAR, PAX path overrides and GNU long names. */
class SCBRIDGE_API FSCTarPackageSource final : public FSCPackageSource
{
public:
    explicit FSCTarPackageSource(FSCPackageBytes&& InBytes);
    explicit FSCTarPackageSource(TArray64<uint8>&& InBytes) : FSCTarPackageSource(FSCPackageBytes(MoveTemp(InBytes))) {}
    explicit FSCTarPackageSource(TArray<uint8>&& InBytes) : FSCTarPackageSource(FSCPackageBytes(MoveTemp(InBytes))) {}
    bool IsValid() const { return Error.IsEmpty(); }
    const FString& GetError() const { return Error; }
    bool Exists(const FString& Path) const override;
    bool ReadBytes(const FString& Path, TArray<uint8>& Out, FString& OutError) const override;
    TArray<FString> ListFiles(const FString& Prefix = TEXT("")) const override;
    FString ContentId() const override;
private:
    struct FEntry { int64 Offset; int64 Size; };
    FSCPackageBytes Bytes; // a whole ship at LOD 0 exceeds 2 GiB; each entry stays below it (ReadBytes)
    struct FExactPathKeys : BaseKeyFuncs<TPair<FString, FEntry>, FString, false>
    {
        static const FString& GetSetKey(const TPair<FString, FEntry>& Entry) { return Entry.Key; }
        static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
        static uint32 GetKeyHash(const FString& Path) { return FCrc::StrCrc32(*Path); }
    };
    TMap<FString, FEntry, FDefaultSetAllocator, FExactPathKeys> Entries;
    FString Error;
};

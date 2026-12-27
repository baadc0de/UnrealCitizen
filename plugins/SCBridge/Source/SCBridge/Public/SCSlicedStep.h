// A long function that keeps to the frame's time: it stops at its pauses and goes on there in a later frame.
#pragma once
#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"
#include <coroutine>

/** What such a function returns (a C++20 coroutine: its locals stay where they are while it waits). It starts with the first
 *  Resume, runs on the thread that resumes it, and is dropped with its locals when this handle goes. Between two slices
 *  frames are drawn, actors tick and garbage is collected: what it keeps has to be referenced by somebody else. */
class FSCSlicedStep
{
public:
    struct promise_type
    {
        double Deadline = 0; // FPlatformTime::Seconds(); 0: the pauses do nothing
        FSCSlicedStep get_return_object() { return FSCSlicedStep(std::coroutine_handle<promise_type>::from_promise(*this)); }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() noexcept {}
        void unhandled_exception() noexcept {}
    };
    /** `co_await FPause();` between two parts: stops there only when the slice's time is used up. */
    struct FPause
    {
        bool await_ready() const noexcept { return false; }
        bool await_suspend(std::coroutine_handle<promise_type> Handle) const noexcept
        {
            const double Deadline = Handle.promise().Deadline;
            return Deadline > 0 && FPlatformTime::Seconds() >= Deadline;
        }
        void await_resume() const noexcept {}
    };
    /** `co_await FNextFrame();`: waits for something else, stops there whatever time is left (not in a step without a Deadline). */
    struct FNextFrame
    {
        bool await_ready() const noexcept { return false; }
        bool await_suspend(std::coroutine_handle<promise_type> Handle) const noexcept { return Handle.promise().Deadline > 0; }
        void await_resume() const noexcept {}
    };
    /** `co_await FDeadline()`: the running slice's Deadline, for a step that runs another one:
     *  `while (!Inner.Resume(co_await FDeadline())) co_await FPause();` */
    struct FDeadline
    {
        double Deadline = 0;
        bool await_ready() const noexcept { return false; }
        bool await_suspend(std::coroutine_handle<promise_type> Handle) noexcept
        {
            Deadline = Handle.promise().Deadline;
            return false;
        }
        double await_resume() const noexcept { return Deadline; }
    };

    FSCSlicedStep() = default;
    FSCSlicedStep(FSCSlicedStep&& Other) : Handle(Other.Handle) { Other.Handle = nullptr; }
    FSCSlicedStep& operator=(FSCSlicedStep&& Other)
    {
        if (this != &Other)
        {
            Reset();
            Swap(Handle, Other.Handle);
        }
        return *this;
    }
    ~FSCSlicedStep() { Reset(); }

    explicit operator bool() const { return bool(Handle); }
    /** Runs to its end, or to the first pause after Deadline (0: to its end). True when it has ended. */
    bool Resume(double Deadline)
    {
        check(Handle && !Handle.done());
        Handle.promise().Deadline = Deadline;
        Handle.resume();
        return Handle.done();
    }
    void Reset()
    {
        if (Handle) Handle.destroy();
        Handle = nullptr;
    }

private:
    explicit FSCSlicedStep(std::coroutine_handle<promise_type> In) : Handle(In) {}
    std::coroutine_handle<promise_type> Handle;
};

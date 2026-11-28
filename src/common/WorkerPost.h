// WorkerPost.h -- hand results from a worker thread to the UI thread (Q-M17,
// A-M9, Q-M18).
//
//   PostOwned(hwnd, msg, wParam, std::unique_ptr<T>)
//       Posts the pointer as lParam and gives up ownership only when PostMessage
//       succeeds. On failure (window gone, queue full) the object is freed here,
//       so nothing leaks. Returns whether the message was posted.
//   TakePosted<T>(lParam)
//       The receiving handler takes ownership back as a unique_ptr.
//   DrainPosted<T>(hwnd, msg)
//       Called on the UI thread from OnDestroy, after the worker has stopped,
//       to free payloads still waiting in the queue.
//   PostBatch<T>
//       For floods. The worker pushes values into a locked vector and only one
//       wake-up message is in flight at a time, so the 10,000-message queue quota
//       is never reached and no line is dropped. The UI thread takes the whole
//       batch at once with TakeAll.
//   CancelSource and CancelToken
//       std::stop_source and std::stop_token. Give the worker a std::jthread, or
//       pass it a token, and test stop_requested() between steps of a long scan.
//       request_stop() from the UI thread (Cancel, OnDestroy) ends the scan.
//
// Shutdown order for a frame: request stop, join the worker, then DrainPosted.
// A worker that is still running can post after the drain.
#pragma once

#include <windows.h>

#include <memory>
#include <mutex>
#include <stop_token>
#include <utility>
#include <vector>

namespace rews
{
    using CancelSource = std::stop_source;
    using CancelToken = std::stop_token;

    template <class T>
    [[nodiscard]] bool PostOwned(HWND hwnd, UINT msg, WPARAM wParam, std::unique_ptr<T> payload)
    {
        if (!::PostMessageW(hwnd, msg, wParam, reinterpret_cast<LPARAM>(payload.get())))
        {
            return false; // payload still owns the object and frees it here
        }
        static_cast<void>(payload.release()); // the queue owns it until TakePosted
        return true;
    }

    template <class T>
    [[nodiscard]] std::unique_ptr<T> TakePosted(LPARAM lParam) noexcept
    {
        return std::unique_ptr<T>(reinterpret_cast<T*>(lParam));
    }

    // Free every queued msg for hwnd. Only the thread that owns hwnd can do this.
    template <class T>
    void DrainPosted(HWND hwnd, UINT msg) noexcept
    {
        MSG m{};
        while (::PeekMessageW(&m, hwnd, msg, msg, PM_REMOVE))
        {
            static_cast<void>(TakePosted<T>(m.lParam));
        }
    }

    template <class T>
    class PostBatch
    {
      public:
        PostBatch(HWND hwnd, UINT msg) noexcept
            : hwnd_(hwnd)
            , msg_(msg)
        {
        }

        ~PostBatch() = default;
        PostBatch(const PostBatch&) = delete;
        PostBatch& operator=(const PostBatch&) = delete;
        PostBatch(PostBatch&&) = delete;
        PostBatch& operator=(PostBatch&&) = delete;

        // Worker side. Queues the value and wakes the window if no wake-up is
        // pending. Returns false only when a wake-up was needed and could not be
        // posted. The value stays queued, and the next Push tries again.
        bool Push(T value)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            items_.push_back(std::move(value));
            if (wakePending_)
            {
                return true;
            }
            wakePending_ = ::PostMessageW(hwnd_, msg_, 0, 0) != FALSE;
            return wakePending_;
        }

        // UI side, from the msg handler. Takes everything queued so far.
        [[nodiscard]] std::vector<T> TakeAll()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            wakePending_ = false;
            return std::exchange(items_, {});
        }

      private:
        HWND hwnd_ = nullptr;
        UINT msg_ = 0;
        std::mutex mutex_;
        std::vector<T> items_;
        bool wakePending_ = false;
    };
}

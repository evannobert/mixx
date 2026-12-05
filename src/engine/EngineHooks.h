#pragma once

#include <functional>
#include <mutex>

#include <juce_gui_basics/juce_gui_basics.h>

// UI-to-engine callback hooks so src/engine/ never includes src/ui/ headers directly.
// The GUI application registers its providers via WindowOwner; headless builds (mixx_engine)
// leave them unset and get safe no-op fallbacks.
namespace mixx::engine
{
namespace detail
{
inline std::mutex& hookMutex()
{
    static std::mutex m;
    return m;
}

inline std::function<void*()>& mainWindowProvider()
{
    static std::function<void*()> fn;
    return fn;
}

inline std::function<juce::Image()>& windowIconProvider()
{
    static std::function<juce::Image()> fn;
    return fn;
}

inline std::function<bool (const juce::KeyPress&)>& secondaryKeyHandler()
{
    static std::function<bool (const juce::KeyPress&)> fn;
    return fn;
}
} // namespace detail

inline void setMainWindowHandleProvider (std::function<void*()> provider)
{
    std::lock_guard<std::mutex> lock (detail::hookMutex());
    detail::mainWindowProvider() = std::move (provider);
}

inline void* mainWindowHandle()
{
    std::function<void*()> fn;
    {
        std::lock_guard<std::mutex> lock (detail::hookMutex());
        fn = detail::mainWindowProvider();
    }
    return fn != nullptr ? fn() : nullptr;
}

inline void setWindowIconProvider (std::function<juce::Image()> provider)
{
    std::lock_guard<std::mutex> lock (detail::hookMutex());
    detail::windowIconProvider() = std::move (provider);
}

inline juce::Image windowIcon()
{
    std::function<juce::Image()> fn;
    {
        std::lock_guard<std::mutex> lock (detail::hookMutex());
        fn = detail::windowIconProvider();
    }
    return fn != nullptr ? fn() : juce::Image();
}

inline void setSecondaryKeyDispatcher (std::function<bool (const juce::KeyPress&)> dispatcher)
{
    std::lock_guard<std::mutex> lock (detail::hookMutex());
    detail::secondaryKeyHandler() = std::move (dispatcher);
}

inline bool dispatchSecondaryKey (const juce::KeyPress& key)
{
    std::function<bool (const juce::KeyPress&)> fn;
    {
        std::lock_guard<std::mutex> lock (detail::hookMutex());
        fn = detail::secondaryKeyHandler();
    }
    return fn != nullptr && fn (key);
}
} // namespace mixx::engine

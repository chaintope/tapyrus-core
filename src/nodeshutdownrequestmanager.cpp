// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <nodeshutdownrequestmanager.h>

#include <logging.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>

#ifndef WIN32
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

// RequestFromSignal() must not take a lock from a signal handler.
static_assert(std::atomic<NodeShutdownRequestManager*>::is_always_lock_free, "NodeShutdownRequestManager needs a lock-free signal target");

std::atomic<NodeShutdownRequestManager*> NodeShutdownRequestManager::s_signal_target{nullptr};

void NodeShutdownRequestManager::SetMainThread()
{
    LOCK(m_mutex);
    m_main_thread = std::this_thread::get_id();
}

void NodeShutdownRequestManager::Post(const ShutdownCause& cause)
{
    bool on_main_thread;
    {
        LOCK(m_mutex);
        if (std::find(m_posted_causes.begin(), m_posted_causes.end(), cause) == m_posted_causes.end()) {
            m_posted_causes.push_back(cause);
            m_pending.push_back(cause);
        }
        m_posted = true;
        on_main_thread = m_main_thread == std::this_thread::get_id();
    }
    if (cause.kind == ShutdownCause::Kind::FATAL_ERROR) m_fatal_error = true;
    // Logged once, however many times the node is asked.
    if (Request()) LogInfo("Shutdown requested\n");
    // Start-up errors come from init's own chain load: its loops stop at once. No lock is held here:
    // Process() takes m_mutex itself and tells the listeners without it, so they may post or subscribe.
    if (on_main_thread) Process();
}

void NodeShutdownRequestManager::Process()
{
    std::vector<ShutdownCause> pending;
    std::vector<ShutdownListener*> listeners;
    {
        LOCK(m_mutex);
        // The GUI calls this on a timer; the shutdown begins only once it is asked for.
        if (!m_posted) return;
        pending.swap(m_pending);
        listeners = m_listeners;
    }
    m_status.SetInProgress();
    for (const ShutdownCause& cause : pending) {
        for (ShutdownListener* listener : listeners) listener->OnShutdownRequested(cause);
    }
}

bool NodeShutdownRequestManager::WasPosted() const
{
    LOCK(m_mutex);
    return m_posted;
}

void NodeShutdownRequestManager::Subscribe(ShutdownListener& listener)
{
    LOCK(m_mutex);
    m_listeners.push_back(&listener);
}

void NodeShutdownRequestManager::Unsubscribe(ShutdownListener& listener)
{
    LOCK(m_mutex);
    m_listeners.erase(std::remove(m_listeners.begin(), m_listeners.end(), &listener), m_listeners.end());
}

void NodeShutdownRequestManager::ReceiveSignals()
{
    s_signal_target = this;
}

void NodeShutdownRequestManager::RequestFromSignal()
{
    if (NodeShutdownRequestManager* target = s_signal_target.load()) target->Request();
}

#ifdef WIN32

NodeShutdownRequestManager::NodeShutdownRequestManager(ShutdownStatus& status)
    : m_status(status), m_main_thread(std::this_thread::get_id()) {}

NodeShutdownRequestManager::~NodeShutdownRequestManager()
{
    NodeShutdownRequestManager* self{this};
    s_signal_target.compare_exchange_strong(self, nullptr);
}

bool NodeShutdownRequestManager::Request()
{
    bool first;
    {
        std::lock_guard<std::mutex> lock(m_wake_mutex);
        first = m_status.Request();
    }
    m_wake_cv.notify_all();
    return first;
}

bool NodeShutdownRequestManager::WaitUntil(std::chrono::steady_clock::time_point deadline)
{
    std::unique_lock<std::mutex> lock(m_wake_mutex);
    // Some standard libraries overflow converting time_point::max() for wait_until.
    if (deadline == std::chrono::steady_clock::time_point::max()) {
        m_wake_cv.wait(lock, [this] { return m_status.IsShutdownRequested(); });
        return true;
    }
    return m_wake_cv.wait_until(lock, deadline, [this] { return m_status.IsShutdownRequested(); });
}

#else

NodeShutdownRequestManager::NodeShutdownRequestManager(ShutdownStatus& status)
    : m_status(status), m_main_thread(std::this_thread::get_id())
{
    int fds[2];
    if (pipe(fds) != 0) throw std::runtime_error("Could not create the shutdown request pipe");
    if (fcntl(fds[0], F_SETFD, FD_CLOEXEC) == -1 || fcntl(fds[1], F_SETFD, FD_CLOEXEC) == -1) {
        // The destructor does not run for a constructor that throws.
        close(fds[0]);
        close(fds[1]);
        throw std::runtime_error("Could not set up the shutdown request pipe");
    }
    m_pipe_read = fds[0];
    m_pipe_write = fds[1];
}

NodeShutdownRequestManager::~NodeShutdownRequestManager()
{
    NodeShutdownRequestManager* self{this};
    s_signal_target.compare_exchange_strong(self, nullptr);
    close(m_pipe_read);
    close(m_pipe_write);
}

bool NodeShutdownRequestManager::Request()
{
    // Only the request that changes the status writes the byte.
    if (!m_status.Request()) return false;
    const uint8_t token{0};
    while (write(m_pipe_write, &token, 1) < 0 && errno == EINTR) {}
    return true;
}

bool NodeShutdownRequestManager::WaitUntil(std::chrono::steady_clock::time_point deadline)
{
    // poll() only reports the byte, so the request stands for other waiters.
    while (!m_status.IsShutdownRequested()) {
        const auto now{std::chrono::steady_clock::now()};
        if (now >= deadline) return false;
        const int64_t remaining_ms{std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count()};
        pollfd fd{m_pipe_read, POLLIN, 0};
        // A signal (EINTR) or the byte arriving ends the poll; the loop checks again.
        poll(&fd, 1, static_cast<int>(std::min<int64_t>(remaining_ms, std::numeric_limits<int>::max())));
    }
    return true;
}

#endif

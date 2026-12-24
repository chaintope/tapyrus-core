// Copyright (c) 2026 Chaintope Inc.
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <lockwaitmonitor.h>

#ifdef DEBUG_LOCKWAIT

#include <logging.h>

#include <algorithm>
#include <locale>
#include <sstream>

namespace {
const char* KindName(LockWaitKind kind)
{
    return kind == LockWaitKind::SHARED ? "shared" : "exclusive";
}

std::string SiteToString(const LockSite& site)
{
    if (site.file == nullptr) return "unknown";
    return std::string(site.file) + ":" + std::to_string(site.line);
}

//! Microseconds with three decimals, without any locale-dependent formatting
std::string Micros(std::chrono::nanoseconds duration)
{
    const int64_t nanos = duration.count();
    const int64_t whole = nanos / int64_t{1000};
    const int64_t fraction = nanos % int64_t{1000};
    std::string result = std::to_string(whole) + ".";
    if (fraction < int64_t{100}) result += "0";
    if (fraction < int64_t{10}) result += "0";
    result += std::to_string(fraction);
    return result;
}
} // namespace

LockWaitMonitor& LockWaitMonitor::Instance()
{
    // Never destroyed, so locks taken during shutdown can still report
    static LockWaitMonitor& monitor = *new LockWaitMonitor();
    return monitor;
}

void LockWaitMonitor::Record(const LockSite& waiter, LockWaitKind kind, const LockSite& holder, std::chrono::nanoseconds waited)
{
    bool warn{false};
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (waited < m_record_threshold) return;

        const Key key(waiter.name != nullptr ? waiter.name : "", waiter.file != nullptr ? waiter.file : "", waiter.line, kind);
        Entry& entry = m_entries[key];
        entry.waiter = waiter;
        entry.kind = kind;
        entry.holder = holder;
        ++entry.count;
        entry.total += waited;
        entry.longest = std::max(entry.longest, waited);

        if (waited >= m_warn_threshold) {
            // One warning per row per second
            const auto now = std::chrono::steady_clock::now();
            auto it = m_last_warning.find(key);
            if (it == m_last_warning.end() || now - it->second >= std::chrono::seconds{1}) {
                m_last_warning[key] = now;
                warn = true;
            }
        }
    }
    if (warn) {
        LogWarning("LOCKWAIT: %s waited %s us for %s (%s) at %s; last taken at %s\n",
                   SiteToString(waiter), Micros(waited), waiter.name != nullptr ? waiter.name : "?", KindName(kind),
                   SiteToString(waiter), SiteToString(holder));
    }
}

void LockWaitMonitor::SetWarnThreshold(std::chrono::nanoseconds threshold)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_warn_threshold = threshold;
}

void LockWaitMonitor::SetRecordThreshold(std::chrono::nanoseconds threshold)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_record_threshold = threshold;
}

std::vector<LockWaitMonitor::Entry> LockWaitMonitor::Snapshot() const
{
    std::vector<Entry> rows;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        rows.reserve(m_entries.size());
        for (const auto& item : m_entries) rows.push_back(item.second);
    }
    std::sort(rows.begin(), rows.end(), [](const Entry& a, const Entry& b) { return a.total > b.total; });
    return rows;
}

std::string LockWaitMonitor::Report() const
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "lock wait report (waits that had to block; times in microseconds)\n";
    const std::vector<Entry> rows = Snapshot();
    if (rows.empty()) {
        out << "  no lock had to be waited for\n";
        return out.str();
    }
    for (const Entry& row : rows) {
        const int64_t mean = row.total.count() / static_cast<int64_t>(row.count);
        out << "  " << (row.waiter.name != nullptr ? row.waiter.name : "?") << " (" << KindName(row.kind) << ") at "
            << SiteToString(row.waiter) << ": " << row.count << " waits, total " << Micros(row.total)
            << ", mean " << Micros(std::chrono::nanoseconds{mean}) << ", longest " << Micros(row.longest)
            << "; last taken at " << SiteToString(row.holder) << "\n";
    }
    return out.str();
}

void LockWaitMonitor::Reset()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_entries.clear();
    m_last_warning.clear();
}

#endif // DEBUG_LOCKWAIT

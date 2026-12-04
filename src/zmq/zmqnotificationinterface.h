// Copyright (c) 2015-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_ZMQ_ZMQNOTIFICATIONINTERFACE_H
#define BITCOIN_ZMQ_ZMQNOTIFICATIONINTERFACE_H

#include <validationinterface.h>
#include <functional>
#include <string>
#include <map>
#include <memory>
#include <list>

class CBlock;
class CBlockIndex;
class CZMQAbstractNotifier;

class CZMQNotificationInterface final : public CValidationInterface
{
public:
    /** What is published where. */
    struct Options {
        //! Notifier type (pubhashblock, pubhashtx, pubrawblock, pubrawtx) to address.
        std::map<std::string, std::string> publish_addresses;
    };

    /** Builds the options from the arguments; implemented by NodeArgsManager, which keeps the argument names. */
    class OptionsBuilder
    {
    public:
        virtual Options BuildZMQOptions() const = 0;

    protected:
        ~OptionsBuilder() = default;
    };

    ~CZMQNotificationInterface();

    std::list<const CZMQAbstractNotifier*> GetActiveNotifiers() const;

    /**
     * Publishes each notifier the built options name at its address; null when they name none.
     * get_block_by_index reads a block for the raw block notifier.
     * signals delivers the events it publishes, once Start() subscribes it.
     */
    static std::unique_ptr<CZMQNotificationInterface> Create(const OptionsBuilder& builder, CMainSignals& signals, std::function<bool(CBlock&, const CBlockIndex*)> get_block_by_index);

    //! Subscribes to the validation signals.
    void Start();
    //! Unsubscribes; safe to call again.
    void Stop();

protected:
    bool Initialize();
    void Shutdown();

    // CValidationInterface
    void TransactionAddedToMempool(const CTransactionRef& tx) override;
    void BlockConnected(const std::shared_ptr<const CBlock>& pblock, const CBlockIndex* pindexConnected, const std::vector<CTransactionRef>& vtxConflicted) override;
    void BlockDisconnected(const std::shared_ptr<const CBlock>& pblock, const CBlockIndex* pindexDisconnected) override;
    void UpdatedBlockTip(const CBlockIndex *pindexNew, const CBlockIndex *pindexFork, bool fInitialDownload) override;

private:
    explicit CZMQNotificationInterface(CMainSignals& signals);

    CMainSignals& m_signals;
    bool m_started{false};
    void *pcontext;
    std::list<CZMQAbstractNotifier*> notifiers;
};

#endif // BITCOIN_ZMQ_ZMQNOTIFICATIONINTERFACE_H

// Copyright (c) 2026 The DeVault developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef DEVAULT_QT_BRIDGEDIALOG_H
#define DEVAULT_QT_BRIDGEDIALOG_H

#include <QWidget>

class ClientModel;
class PlatformStyle;
class WalletModel;

namespace Ui {
class BridgeDialog;
}

/** Collects a DVT amount and EVM destination address for a bridge deposit. */
class BridgeDialog : public QWidget {
    Q_OBJECT

public:
    explicit BridgeDialog(const PlatformStyle *platformStyle,
                          QWidget *parent = nullptr);
    ~BridgeDialog();

    void setClientModel(ClientModel *clientModel);
    void setModel(WalletModel *model);

public Q_SLOTS:
    void clear();

Q_SIGNALS:
    void message(const QString &title, const QString &message,
                 unsigned int style);

private Q_SLOTS:
    void onBridgeClicked();
    void updateDisplayUnit();

private:
    Ui::BridgeDialog *ui;
    ClientModel *clientModel{nullptr};
    WalletModel *model{nullptr};
    const PlatformStyle *platformStyle;

    void refreshBridgeAddressLabel();
};

#endif // DEVAULT_QT_BRIDGEDIALOG_H

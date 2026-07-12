// Copyright (c) 2026 The DeVault developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/bridgedialog.h>
#include <qt/forms/ui_bridgedialog.h>

#include <config.h>
#include <interfaces/node.h>
#include <qt/optionsmodel.h>
#include <qt/walletmodel.h>
#include <ui_interface.h>
#include <util/moneystr.h>
#include <util/system.h>

#include <univalue.h>

#include <QUrl>

#include <exception>

namespace {

QString stripHexPrefix(const QString &value) {
    return value.startsWith("0x", Qt::CaseInsensitive) ? value.mid(2) : value;
}

bool isEvmAddress(const QString &value) {
    if (value.size() != 40) return false;
    for (const QChar character : value) {
        if (!character.isDigit() &&
            !(character >= QLatin1Char('a') && character <= QLatin1Char('f')) &&
            !(character >= QLatin1Char('A') && character <= QLatin1Char('F'))) {
            return false;
        }
    }
    return true;
}

} // namespace

BridgeDialog::BridgeDialog(const PlatformStyle *_platformStyle, QWidget *parent)
    : QWidget(parent), ui(new Ui::BridgeDialog), platformStyle(_platformStyle) {
    ui->setupUi(this);
    refreshBridgeAddressLabel();
    connect(ui->bridgeButton, &QPushButton::clicked, this, &BridgeDialog::onBridgeClicked);
    connect(ui->clearButton, &QPushButton::clicked, this, &BridgeDialog::clear);
}

BridgeDialog::~BridgeDialog() { delete ui; }

void BridgeDialog::setClientModel(ClientModel *_clientModel) { clientModel = _clientModel; }

void BridgeDialog::setModel(WalletModel *_model) {
    model = _model;
    if (model && model->getOptionsModel()) {
        connect(model->getOptionsModel(), &OptionsModel::displayUnitChanged,
                this, &BridgeDialog::updateDisplayUnit);
        updateDisplayUnit();
    }
}

void BridgeDialog::clear() {
    ui->amountField->clear();
    ui->evmAddressEdit->clear();
    ui->statusLabel->clear();
}

void BridgeDialog::updateDisplayUnit() {
    if (model && model->getOptionsModel()) {
        ui->amountField->setDisplayUnit(model->getOptionsModel()->getDisplayUnit());
    }
}

void BridgeDialog::refreshBridgeAddressLabel() {
    const std::string bridge_address = gArgs.GetArg("-bridgeaddress", "");
    ui->bridgeAddrLabel->setText(bridge_address.empty()
        ? tr("(not set — start node with -bridgeaddress=<addr>)")
        : QString::fromStdString(bridge_address));
}

void BridgeDialog::onBridgeClicked() {
    if (!model) return;

    const Amount amount = ui->amountField->value();
    if (amount <= Amount::zero()) {
        ui->statusLabel->setText(tr("Enter a positive amount to bridge."));
        return;
    }
    const QString evm_address = stripHexPrefix(ui->evmAddressEdit->text().trimmed());
    if (!isEvmAddress(evm_address)) {
        ui->statusLabel->setText(tr("BSC/EVM address must be 40 hex characters (with or without 0x prefix)."));
        return;
    }
    if (gArgs.GetArg("-bridgeaddress", "").empty()) {
        ui->statusLabel->setText(tr("-bridgeaddress is not set on the node; cannot bridge."));
        return;
    }

    WalletModel::UnlockContext context(model->requestUnlock());
    if (!context.isValid()) {
        ui->statusLabel->setText(tr("Wallet unlock was cancelled."));
        return;
    }

    UniValue::Array params;
    params.emplace_back(FormatMoney(amount));
    params.emplace_back("0x" + evm_address.toStdString());
    const QByteArray encoded_name = QUrl::toPercentEncoding(model->getWalletName());
    const std::string wallet_uri = "/wallet/" +
        std::string(encoded_name.constData(), size_t(encoded_name.length()));
    try {
        const UniValue result = model->node().executeRpc(
            GetMutableConfig(), "bridgesend", UniValue(std::move(params)), wallet_uri);
        const QString txid = QString::fromStdString(result["txid"].get_str());
        const QString bridge_address = QString::fromStdString(result["bridge_addr"].get_str());
        const QString destination = QString::fromStdString(result["evm_addr"].get_str());
        const QString summary = tr("Bridged successfully.\n\nTxID: %1\nBridge address: %2\nBSC/EVM destination: %3")
            .arg(txid, bridge_address, destination);
        ui->statusLabel->setText(summary);
        Q_EMIT message(tr("Bridge sent"), summary, CClientUIInterface::MSG_INFORMATION);
    } catch (const UniValue &error) {
        const UniValue *message_value = error.locate("message");
        const QString message = message_value && message_value->isStr()
            ? QString::fromStdString(message_value->get_str())
            : tr("RPC error");
        ui->statusLabel->setText(tr("Bridge failed: %1").arg(message));
    } catch (const std::exception &error) {
        ui->statusLabel->setText(tr("Bridge failed: %1").arg(QString::fromUtf8(error.what())));
    }
}

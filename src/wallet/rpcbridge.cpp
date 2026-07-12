// Copyright (c) 2026 The DeVault developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <wallet/rpcbridge.h>

#include <amount.h>
#include <config.h>
#include <key_io.h>
#include <net.h>
#include <rpc/protocol.h>
#include <rpc/server.h>
#include <script/script.h>
#include <script/standard.h>
#include <util/moneystr.h>
#include <util/strencodings.h>
#include <util/system.h>
#include <validation.h>
#include <wallet/coincontrol.h>
#include <wallet/rpcwallet.h>
#include <wallet/wallet.h>

#include <univalue.h>

#include <string>
#include <vector>

namespace {

void StripHexPrefix(std::string &value) {
    if (value.size() >= 2 && value[0] == '0' &&
        (value[1] == 'x' || value[1] == 'X')) {
        value.erase(0, 2);
    }
}

UniValue bridgesend(const Config &config, const JSONRPCRequest &request) {
    const std::shared_ptr<CWallet> wallet = GetWalletForJSONRPCRequest(request);
    CWallet *const pwallet = wallet.get();
    if (!EnsureWalletIsAvailable(pwallet, request.fHelp)) {
        return UniValue();
    }

    if (request.fHelp || request.params.size() < 2 || request.params.size() > 4) {
        throw std::runtime_error(
            "bridgesend amount evm_addr ( \"bridge_addr\" \"comment\" )\n"
            "\nSend DVT to the bridge custody address and put the 20-byte BSC/EVM "
            "destination address in an OP_RETURN output.\n" +
            HelpRequiringPassphrase(pwallet) +
            "\nArguments:\n"
            "1. amount          (numeric or string, required) Amount in " + CURRENCY_UNIT + ".\n"
            "2. evm_addr        (string, required) 20-byte BSC/EVM address (40 hex characters, optionally 0x-prefixed).\n"
            "3. bridge_addr     (string, optional) Custody address; defaults to -bridgeaddress.\n"
            "4. comment         (string, optional) Wallet-only comment.\n"
            "\nResult:\n"
            "{\n"
            "  \"txid\": \"hex\",\n"
            "  \"vout_bridge\": n,\n"
            "  \"vout_opreturn\": n,\n"
            "  \"evm_addr\": \"0x...\",\n"
            "  \"bridge_addr\": \"...\"\n"
            "}\n" +
            HelpExampleCli("bridgesend", "1.0 0xabcdefabcdefabcdefabcdefabcdefabcdefabcd") +
            HelpExampleRpc("bridgesend", "1.0, \"0xabcdefabcdefabcdefabcdefabcdefabcdefabcd\""));
    }

    pwallet->BlockUntilSyncedToCurrentChain();
    auto locked_chain = pwallet->chain().lock();
    LOCK(pwallet->cs_wallet);

    const Amount amount = AmountFromValue(request.params[0]);
    if (amount <= Amount::zero()) {
        throw JSONRPCError(RPC_TYPE_ERROR, "Invalid amount for bridgesend");
    }

    std::string evm_address = request.params[1].get_str();
    StripHexPrefix(evm_address);
    if (evm_address.size() != 40 || !IsHex(evm_address)) {
        throw JSONRPCError(RPC_INVALID_PARAMETER,
                           "evm_addr must be a 20-byte hex string (40 hex characters, optionally 0x-prefixed)");
    }
    const std::vector<uint8_t> evm_bytes = ParseHex(evm_address);

    std::string bridge_address;
    if (request.params.size() > 2 && !request.params[2].isNull() &&
        !request.params[2].get_str().empty()) {
        bridge_address = request.params[2].get_str();
    } else {
        bridge_address = gArgs.GetArg("-bridgeaddress", "");
    }
    if (bridge_address.empty()) {
        throw JSONRPCError(RPC_INVALID_PARAMETER,
                           "No bridge address provided and -bridgeaddress is not set");
    }
    const CTxDestination bridge_destination =
        DecodeDestination(bridge_address, config.GetChainParams());
    if (!IsValidDestination(bridge_destination)) {
        throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY,
                           "Invalid bridge address: " + bridge_address);
    }

    mapValue_t map_value;
    if (request.params.size() > 3 && !request.params[3].isNull() &&
        !request.params[3].get_str().empty()) {
        map_value["comment"] = request.params[3].get_str();
    }

    EnsureWalletIsUnlocked(pwallet);
    if (pwallet->GetBroadcastTransactions() && !g_connman) {
        throw JSONRPCError(RPC_CLIENT_P2P_DISABLED,
                           "Error: Peer-to-peer functionality missing or disabled");
    }

    const CScript bridge_script = GetScriptForDestination(bridge_destination);
    const CScript op_return_script = CScript() << OP_RETURN << evm_bytes;
    const std::vector<CRecipient> recipients{
        {bridge_script, amount, {}, false},
        {op_return_script, Amount::zero(), {}, false},
    };

    CReserveKey reserve_key(pwallet);
    Amount fee_required;
    int change_position = -1;
    std::string error;
    CCoinControl coin_control;
    CTransactionRef tx;
    const auto create_result = pwallet->CreateTransaction(
        *locked_chain, recipients, tx, reserve_key, fee_required, change_position,
        error, coin_control);
    if (create_result != CreateTransactionResult::CT_OK) {
        const RPCErrorCode code = create_result == CreateTransactionResult::CT_INSUFFICIENT_FUNDS
                             ? RPC_WALLET_INSUFFICIENT_FUNDS
                             : RPC_WALLET_ERROR;
        throw JSONRPCError(code, error);
    }

    CValidationState state;
    if (!pwallet->CommitTransaction(tx, std::move(map_value), {} /* order_form */,
                                    reserve_key, g_connman.get(), state)) {
        throw JSONRPCError(RPC_WALLET_ERROR,
                           strprintf("Error: the transaction was rejected: %s",
                                     FormatStateMessage(state)));
    }

    int bridge_vout = -1;
    int op_return_vout = -1;
    for (size_t i = 0; i < tx->vout.size(); ++i) {
        if (bridge_vout < 0 && tx->vout[i].scriptPubKey == bridge_script) {
            bridge_vout = static_cast<int>(i);
        } else if (op_return_vout < 0 && tx->vout[i].scriptPubKey == op_return_script) {
            op_return_vout = static_cast<int>(i);
        }
    }

    UniValue::Object result;
    result.emplace_back("txid", tx->GetId().GetHex());
    result.emplace_back("vout_bridge", bridge_vout);
    result.emplace_back("vout_opreturn", op_return_vout);
    result.emplace_back("evm_addr", "0x" + evm_address);
    result.emplace_back("bridge_addr", EncodeDestination(bridge_destination, config));
    return UniValue(std::move(result));
}

const ContextFreeRPCCommand commands[] = {
    {"wallet", "bridgesend", bridgesend,
     {"amount", "evm_addr", "bridge_addr", "comment"}},
};

} // namespace

void RegisterBridgeRPCCommands(CRPCTable &table) {
    for (const auto &command : commands) {
        table.appendCommand(command.name, &command);
    }
}

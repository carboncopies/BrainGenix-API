//==============================================================//
// This file is part of the BrainGenix-API Unified API Endpoint //
//==============================================================//

/*
    Description: This file provides the server shared data struct.
    Additional Notes: None
    Date Created: 2023-06-23
*/

#pragma once

// Standard Libraries (BG convention: use <> instead of "")
#include <string>
#include <atomic>
#include <memory>
#include <mutex>
#include <chrono>

// Third-Party Libraries (BG convention: use <> instead of "")
#include <rpc/client.h>

// Internal Libraries (BG convention: use <> instead of "")
#include <Util/Types.h>
#include <Cluster/VSDA/VSDAConnectionManager.h>


class VSDAConnectionManager;
struct Config;


/**
 * @brief This struct is passed into the callback for each of the resource handlers,
 * and provides access to shared resources (like the database connector).
 * 
 * @details This object must be thread-safe, as multiple server threads may access it at any time.
 */
struct Server {

    std::atomic<int> TotalQueries = 0; /**< Tracks the total number of API queries received. */
    std::atomic<bgServiceStatus> APIState = SERVICE_HEALTHY; /**< Enum indicating the overall system status. */
    std::atomic<bgServiceStatus> NESState = SERVICE_CONFIG_ERR; /**< Enum indicating the NES system status. */
    std::atomic<bgServiceStatus> EVMState = SERVICE_CONFIG_ERR; /**< Enum indicating the EVM system status. */

    // The connection manager thread replaces the clients when it reconnects, while
    // request threads use them. A shared_ptr may not be read and written at the
    // same time without synchronization (a torn copy can free the client twice),
    // so use only GetNESClient()/SetNESClient() and GetEVMClient()/SetEVMClient().
    std::shared_ptr<::rpc::client> NESClient; /**< Shared pointer to the RPC client service for NES. Access through GetNESClient()/SetNESClient(). */
    std::shared_ptr<::rpc::client> EVMClient; /**< Shared pointer to the RPC client service for EVM. Access through GetEVMClient()/SetEVMClient(). */

    std::shared_ptr<::rpc::client> GetNESClient() const { return std::atomic_load(&NESClient); }
    void SetNESClient(std::shared_ptr<::rpc::client> _Client) { std::atomic_store(&NESClient, std::move(_Client)); }
    std::shared_ptr<::rpc::client> GetEVMClient() const { return std::atomic_load(&EVMClient); }
    void SetEVMClient(std::shared_ptr<::rpc::client> _Client) { std::atomic_store(&EVMClient, std::move(_Client)); }

    /** Stores the NES route checksum and manifest fetched during the handshake. */
    void SetNESAPIInfo(const std::string& _Checksum, const std::string& _Manifest) {
        std::lock_guard<std::mutex> Lock(NESAPIInfoMutex_);
        NESAPIChecksum_ = _Checksum;
        NESAPIManifest_ = _Manifest;
    }
    /** Copies the NES route checksum and manifest (empty until the first successful handshake). */
    void GetNESAPIInfo(std::string* _Checksum, std::string* _Manifest) const {
        std::lock_guard<std::mutex> Lock(NESAPIInfoMutex_);
        *_Checksum = NESAPIChecksum_;
        *_Manifest = NESAPIManifest_;
    }

    std::atomic_bool* IsNESClientHealthy_; /**< Indicates if the NES client is ready to handle queries. */
    std::atomic_bool* IsEVMClientHealthy_; /**< Indicates if the EVM client is ready to handle queries. */

    VSDAConnectionManager* Manager_;

    std::chrono::system_clock::time_point StartedAt = std::chrono::system_clock::now(); /**< When this API process started. */
    const Config* Config_ = nullptr; /**< Startup configuration (listen port, upstream hosts), set in main(). */

private:
    mutable std::mutex NESAPIInfoMutex_; /**< Guards the two strings below. */
    std::string NESAPIChecksum_; /**< Checksum of all NES sub-routes, fetched during handshake. */
    std::string NESAPIManifest_; /**< JSON list of all NES sub-routes, fetched during handshake. */

};



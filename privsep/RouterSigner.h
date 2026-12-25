/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: purpose-bound RouterInfo signing worker.
 */
#ifndef I2PD_PRIVSEP_ROUTER_SIGNER_H
#define I2PD_PRIVSEP_ROUTER_SIGNER_H

#if defined(__linux__) && !defined(__ANDROID__)
#include <memory>
#include <string>
#include "RouterInfo.h"

namespace i2p::privsep
{
/// Own one authenticated worker for one pre-provisioned router.keys.
/// Load before transport startup. Stop retires this object permanently.
std::shared_ptr<i2p::data::RouterInfoSigner> MakeRouterSigner (std::string keyFile, bool allowSSU2 = false);
/// Owned worker pid for diagnostics, or -1 when no worker is owned. A
/// positive pid does not imply worker readiness.
long RouterSignerWorkerPid (const std::shared_ptr<i2p::data::RouterInfoSigner> & signer);

/// Adopt descriptor 3 after validating the worker hello. No local
/// key path, generic signing operation or worker restart is supported.
int RunRouterSigner (int fd);
}
#endif
#endif

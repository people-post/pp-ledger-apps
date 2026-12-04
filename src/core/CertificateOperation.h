#pragma once
// A certificate several operators sign, carried as a file (projects/operator-app OP002, DESIGN.md § The certificate
// operation file): the sibling of pp-ledger's operation file, so opening, reviewing, signing and merging are one path.
// The meaning comes from the bytes: what a reviewer sees is decoded from `body`, never from `service` or `notes`.
// The codec is pp-cpp-core's (net's pp_lib_net_certificate, OP008), which links no network code (AD005).

#include "core/SigningLog.h"
#include "core/Vault.h"
#include "core/net/certificate/RelayCertificate.h"

#include "common/Error.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace apps {

inline constexpr char kCertificateOperationFormat[] = "pp-service-certificate-operation";
inline constexpr int kCertificateOperationVersion = 1;
/** The one kind so far: a relay certificate (pp-browser SIGNED_FORMATS § 3). Set changes, nodes, ledger relays follow. */
inline constexpr char kRelayCertificateKind[] = "relay-certificate";

/** One operator's signature: its index in `CertificateOperation::publicKeys`, and the raw ML-DSA-65 signature. */
struct CertificateSignature {
  uint32_t index{0};
  std::string signature;
};

/** The file's fields, as written. */
struct CertificateOperation {
  std::string kind;
  /** The service's id as the body says it (a relay's: its relay id), and its name as the coordinator wrote it. */
  std::string serviceId;
  std::string serviceName;
  /** The certificate body, the exact bytes signed over (pp-cpp-core's EncodeRelayCertificateBody). */
  std::string body;
  /** The operator set in force: its threshold, and its raw ML-DSA-65 keys in the set's order. */
  uint32_t threshold{0};
  std::vector<std::string> publicKeys;
  /** Collected in any order. */
  std::vector<CertificateSignature> signatures;
  std::string notes;
  /** Unix seconds when it was made. */
  int64_t createdAt{0};
};

/** A certificate operation as a reviewer sees it. */
struct CertificateReview {
  CertificateOperation operation;
  /** Decoded from `operation.body`. */
  pp::core::RelayCertificateBody certificate;
  pp::core::RelayId relayId;
  /** The keys (indices into `operation.publicKeys`) whose signature verifies, each once, in index order. */
  std::vector<uint32_t> signedBy;
  /** Whether `signedBy` reaches the threshold. */
  bool complete() const { return signedBy.size() >= operation.threshold; }
};

/**
 * A new operation for relay certificate `body` (its founding set, any set changes, the hot keys and origins): the
 * signers are the set in force; no signature yet. Refused: a body that does not encode and decode back the same.
 */
pp::Roe<CertificateOperation> newRelayCertificateOperation(const pp::core::RelayCertificateBody &body,
                                                           const std::string &serviceName, const std::string &notes,
                                                           int64_t now);

std::string toJson(const CertificateOperation &operation);
pp::Roe<CertificateOperation> certificateOperationFromJson(const std::string &json);
pp::Roe<CertificateOperation> loadCertificateOperation(const std::string &path);
/** Write `operation` to a new file `path`. */
pp::Roe<void> saveCertificateOperation(const CertificateOperation &operation, const std::string &path);

/**
 * Review an operation: its body decoded, its service id and signers checked against it (the body's relay id and set
 * in force), every signature checked. A signature that does not verify, or a key's second, refuses the file: it was
 * changed, or mixed with another operation.
 */
pp::Roe<CertificateReview> reviewCertificateOperation(const CertificateOperation &operation);
pp::Roe<CertificateReview> openCertificateOperation(const std::string &path);

/** The bytes a signature covers: the body's signed bytes ("pp-browser:relay-certificate" 00 ‖ 1 ‖ body). */
std::string certificateSigningMessage(const CertificateReview &review);
/** What the signing log keys a body by: its kind's sequence (a relay certificate's `sequence`). */
uint64_t certificateSequence(const CertificateReview &review);
/** The body's SHA-256, hex: what the signing log keeps and two copies compare. */
std::string certificateDigest(const CertificateOperation &operation);

/** The vault keys that may sign now: among the signers, not signed yet. */
std::vector<KeyInfo> certificateKeysToSign(const CertificateReview &review, const std::vector<KeyInfo> &vaultKeys);

/**
 * Sign with vault key `id` (OP005): refused when this vault signed another body at this service, kind and sequence
 * (saying which), and when the key is not a signer or has signed. The signature is added to `review` and logged.
 */
pp::Roe<void> signCertificateOperation(Vault &vault, const std::string &id, CertificateReview &review);

/**
 * Add the signatures of copies signed apart (each opened like any file for review): only signatures may differ.
 * The number of signers gained.
 */
pp::Roe<size_t> addCertificateCopies(CertificateReview &review, const std::vector<CertificateOperation> &copies);

/**
 * The certificate the signatures make (`threshold` of them, in index order), read as its readers read it at `nowMs`:
 * pinned to the body's relay id, its rules checked. Refused with the readers' verdict.
 */
pp::Roe<pp::core::RelayCertificate> combineRelayCertificate(const CertificateReview &review, int64_t nowMs);
/**
 * That certificate as a `.ppcert` file (pp-specs contracts/sharing/FILES.md § The certificate file): kind
 * `relay-certificate`, its bytes, and a note naming the service, relay id and sequence. Refused as combining is.
 */
pp::Roe<std::string> relayCertificateFileJson(const CertificateReview &review, int64_t nowMs);
/** Write it to a new file `path`. */
pp::Roe<void> saveRelayCertificateFile(const CertificateReview &review, int64_t nowMs, const std::string &path);

} // namespace apps

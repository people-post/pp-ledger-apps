#include "core/CertificateOperation.h"

#include "core/AtomicFile.h"
#include "core/SharedFiles.h"
#include "core/crypto/TypedBlob.h"
#include "core/people/card/SharedFile.h"
#include "ledger/common/Utilities.h"
#include "common/io/Json.h"
#include "crypto/SodiumUtil.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace apps {

using pp::common::Object;
using pp::common::Value;

namespace {

pp::core::ByteVector bytesOf(const std::string &text) { return pp::core::ByteVector(text.begin(), text.end()); }
std::string stringOf(const pp::core::ByteVector &bytes) { return std::string(bytes.begin(), bytes.end()); }

std::string toBase64(const std::string &bytes) { return pp::crypto::Base64Encode(bytesOf(bytes)); }
std::optional<std::string> fromBase64(const std::string &text) {
  auto bytes = pp::crypto::Base64Decode(text);
  if (!bytes || bytes.value().empty()) {
    return std::nullopt;
  }
  return stringOf(bytes.value());
}

/** The raw ML-DSA-65 keys of an operator set (its typed keys, in the set's order). */
pp::Roe<std::vector<std::string>> rawKeys(const pp::core::OperatorSet &set) {
  std::vector<std::string> out;
  for (const auto &typed : set.keys) {
    const pp::core::TypedRead read = pp::core::ReadTypedBlob(pp::crypto::BlobKind::kSignaturePublicKey, typed, "operator key");
    if (!read.ok() || read.raw.size() != pp::ledger::utl::kMlDsaPublicKeyBytes) {
      return pp::Error("An operator key is not an ML-DSA-65 key this app signs with");
    }
    out.push_back(stringOf(read.raw));
  }
  return out;
}

const pp::core::OperatorSet &setInForce(const pp::core::RelayCertificateBody &body) {
  return body.changes.empty() ? body.founding : body.changes.back().new_set;
}

int64_t nowSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}

} // namespace

pp::Roe<CertificateOperation> newRelayCertificateOperation(const pp::core::RelayCertificateBody &body,
                                                           const std::string &serviceName, const std::string &notes,
                                                           int64_t now) {
  const pp::core::ByteVector encoded = pp::core::EncodeRelayCertificateBody(body);
  auto decoded = pp::core::DecodeRelayCertificateBody(encoded);
  if (!decoded || !(decoded.value() == body)) {
    return pp::Error("The certificate's fields do not make a body its readers parse" +
                     (decoded ? std::string() : ": " + decoded.error().message));
  }
  const pp::core::OperatorSet &set = setInForce(body);
  auto keys = rawKeys(set);
  if (!keys) {
    return keys.error();
  }
  CertificateOperation operation;
  operation.kind = kRelayCertificateKind;
  operation.serviceId = body.founding.Id().ToString();
  operation.serviceName = serviceName;
  operation.body = stringOf(encoded);
  operation.threshold = set.threshold;
  operation.publicKeys = std::move(keys.value());
  operation.notes = notes;
  operation.createdAt = now;
  return operation;
}

std::string toJson(const CertificateOperation &operation) {
  Object root;
  root.set("format", kCertificateOperationFormat);
  root.setJsonUInt("version", kCertificateOperationVersion);
  root.set("kind", operation.kind);
  auto service = std::make_shared<Object>();
  service->set("id", operation.serviceId);
  service->set("name", operation.serviceName);
  root.set("service", Value(std::move(service)));
  root.set("body", toBase64(operation.body));
  auto signers = std::make_shared<Object>();
  signers->setJsonUInt("threshold", operation.threshold);
  std::vector<Value> keys;
  for (const auto &key : operation.publicKeys) {
    keys.emplace_back(toBase64(key));
  }
  signers->set("publicKeys", Object::array(std::move(keys)));
  root.set("signers", Value(std::move(signers)));
  std::vector<Value> signatures;
  for (const auto &signature : operation.signatures) {
    auto entry = std::make_shared<Object>();
    entry->setJsonUInt("index", signature.index);
    entry->set("signature", toBase64(signature.signature));
    signatures.emplace_back(std::move(entry));
  }
  root.set("signatures", Object::array(std::move(signatures)));
  root.set("notes", operation.notes);
  root.setJsonUInt("createdAt", static_cast<uint64_t>(std::max<int64_t>(operation.createdAt, 0)));
  return pp::common::io::objectToJsonString(root, 2) + "\n";
}

pp::Roe<CertificateOperation> certificateOperationFromJson(const std::string &json) {
  Object root;
  if (!pp::common::io::objectFromJsonString(root, json) || root.getString("format") != kCertificateOperationFormat) {
    return pp::Error("Not a certificate operation");
  }
  if (root.getNonNegInt("version") != static_cast<uint64_t>(kCertificateOperationVersion)) {
    return pp::Error("A certificate operation of a version this app does not read");
  }
  const pp::Error damaged("The certificate operation is damaged");
  CertificateOperation operation;
  operation.kind = root.getString("kind").value_or("");
  if (operation.kind != kRelayCertificateKind) {
    return pp::Error("A certificate operation of a kind this app does not read (" + operation.kind + ")");
  }
  const Object *service = root.getObject("service");
  const Object *signers = root.getObject("signers");
  const auto body = fromBase64(root.getString("body").value_or(""));
  if (!service || !signers || !body) {
    return damaged;
  }
  operation.serviceId = service->getString("id").value_or("");
  operation.serviceName = service->getString("name").value_or("");
  operation.body = *body;
  operation.threshold = static_cast<uint32_t>(signers->getNonNegInt("threshold").value_or(0));
  if (const auto *keys = signers->getArray("publicKeys")) {
    for (const auto &value : keys->elements) {
      const auto encoded = pp::common::asString(value);
      const auto key = encoded ? fromBase64(*encoded) : std::nullopt;
      if (!key || key->size() != pp::ledger::utl::kMlDsaPublicKeyBytes) {
        return damaged;
      }
      operation.publicKeys.push_back(*key);
    }
  }
  if (const auto *signatures = root.getArray("signatures")) {
    for (const auto &value : signatures->elements) {
      const Object *entry = pp::common::asObject(value);
      const auto index = entry ? entry->getNonNegInt("index") : std::nullopt;
      const auto signature = entry ? fromBase64(entry->getString("signature").value_or("")) : std::nullopt;
      if (!index || !signature) {
        return damaged;
      }
      operation.signatures.push_back({static_cast<uint32_t>(*index), *signature});
    }
  }
  operation.notes = root.getString("notes").value_or("");
  operation.createdAt = static_cast<int64_t>(root.getNonNegInt("createdAt").value_or(0));
  if (operation.serviceId.empty() || operation.publicKeys.empty() || operation.threshold < 1 ||
      operation.threshold > operation.publicKeys.size()) {
    return damaged;
  }
  return operation;
}

pp::Roe<CertificateOperation> loadCertificateOperation(const std::string &path) {
  auto json = readSharedFile(path);
  if (!json) {
    return json.error();
  }
  auto operation = certificateOperationFromJson(json.value());
  if (!operation) {
    return pp::Error(path + ": " + operation.error().message);
  }
  return operation;
}

pp::Roe<void> saveCertificateOperation(const CertificateOperation &operation, const std::string &path) {
  return writeNewFile(path, toJson(operation));
}

pp::Roe<CertificateReview> reviewCertificateOperation(const CertificateOperation &operation) {
  if (operation.kind != kRelayCertificateKind) {
    return pp::Error("A certificate operation of a kind this app does not read (" + operation.kind + ")");
  }
  auto body = pp::core::DecodeRelayCertificateBody(bytesOf(operation.body));
  if (!body) {
    return pp::Error("The certificate body does not parse: " + body.error().message);
  }
  CertificateReview review;
  review.certificate = std::move(body.value());
  review.relayId = review.certificate.founding.Id();
  // The file's service and signers are checks on the body, never what it means.
  if (operation.serviceId != review.relayId.ToString()) {
    return pp::Error("The file names relay " + operation.serviceId + ", but its body is relay " +
                     review.relayId.ToString() + "'s: it was changed, or mixed with another operation");
  }
  const pp::core::OperatorSet &set = setInForce(review.certificate);
  auto keys = rawKeys(set);
  if (!keys) {
    return keys.error();
  }
  if (keys.value() != operation.publicKeys || set.threshold != operation.threshold) {
    return pp::Error("The file's signers are not the body's operator set in force: it was changed");
  }
  review.operation = operation;
  const std::string message = certificateSigningMessage(review);
  std::set<uint32_t> verified;
  for (const auto &signature : operation.signatures) {
    if (signature.index >= operation.publicKeys.size() ||
        !pp::ledger::utl::mlDsaVerify(operation.publicKeys[signature.index], message, signature.signature)) {
      return pp::Error("The file carries a signature by no signer: it was changed, or mixed with another "
                       "operation. Ask for a fresh copy");
    }
    if (!verified.insert(signature.index).second) {
      return pp::Error("The file carries a signer's signature twice: it was changed. Ask for a fresh copy");
    }
  }
  review.signedBy.assign(verified.begin(), verified.end());
  return review;
}

pp::Roe<CertificateReview> openCertificateOperation(const std::string &path) {
  auto operation = loadCertificateOperation(path);
  if (!operation) {
    return operation.error();
  }
  auto review = reviewCertificateOperation(operation.value());
  if (!review) {
    return pp::Error(path + ": " + review.error().message);
  }
  return review;
}

std::string certificateSigningMessage(const CertificateReview &review) {
  return stringOf(pp::core::RelayCertificateSignedBytes(review.certificate));
}

uint64_t certificateSequence(const CertificateReview &review) { return review.certificate.sequence; }

std::string certificateDigest(const CertificateOperation &operation) { return pp::ledger::utl::sha256(operation.body); }

std::vector<KeyInfo> certificateKeysToSign(const CertificateReview &review, const std::vector<KeyInfo> &vaultKeys) {
  std::vector<KeyInfo> out;
  const auto &keys = review.operation.publicKeys;
  for (const auto &key : vaultKeys) {
    const auto it = std::find(keys.begin(), keys.end(), key.publicKey);
    if (it == keys.end()) {
      continue;
    }
    const auto index = static_cast<uint32_t>(it - keys.begin());
    if (std::find(review.signedBy.begin(), review.signedBy.end(), index) == review.signedBy.end()) {
      out.push_back(key);
    }
  }
  return out;
}

pp::Roe<void> signCertificateOperation(Vault &vault, const std::string &id, CertificateReview &review) {
  auto key = vault.key(id);
  if (!key) {
    return key.error();
  }
  const auto &keys = review.operation.publicKeys;
  const auto it = std::find(keys.begin(), keys.end(), key.value().publicKey);
  if (it == keys.end()) {
    return pp::Error("This key is not one of the certificate's signers");
  }
  const auto index = static_cast<uint32_t>(it - keys.begin());
  if (std::find(review.signedBy.begin(), review.signedBy.end(), index) != review.signedBy.end()) {
    return pp::Error("This key has signed this certificate already");
  }
  auto log = SigningLog::load(vault);
  if (!log) {
    return log.error();
  }
  const SignedBody entry{.service = review.operation.serviceId,
                         .kind = review.operation.kind,
                         .sequence = certificateSequence(review),
                         .digest = certificateDigest(review.operation),
                         .keyId = id,
                         .signedAt = nowSeconds()};
  // Logged before the signature exists: a signature this vault made is always in its log.
  if (auto recorded = log.value().record(entry); !recorded) {
    return recorded.error();
  }
  if (auto saved = log.value().save(vault); !saved) {
    return saved.error();
  }
  auto signature = vault.sign(id, certificateSigningMessage(review));
  if (!signature) {
    return signature.error();
  }
  review.operation.signatures.push_back({index, signature.value()});
  review.signedBy.insert(std::upper_bound(review.signedBy.begin(), review.signedBy.end(), index), index);
  return {};
}

pp::Roe<size_t> addCertificateCopies(CertificateReview &review, const std::vector<CertificateOperation> &copies) {
  const size_t before = review.signedBy.size();
  for (const auto &copy : copies) {
    auto opened = reviewCertificateOperation(copy);
    if (!opened) {
      return opened.error();
    }
    const CertificateOperation &theirs = opened.value().operation;
    const CertificateOperation &ours = review.operation;
    if (theirs.kind != ours.kind || theirs.serviceId != ours.serviceId || theirs.body != ours.body ||
        theirs.threshold != ours.threshold || theirs.publicKeys != ours.publicKeys) {
      return pp::Error("A copy is of another certificate: it was made from another operation file");
    }
    for (const auto &signature : theirs.signatures) {
      if (std::find(review.signedBy.begin(), review.signedBy.end(), signature.index) == review.signedBy.end()) {
        review.operation.signatures.push_back(signature);
        review.signedBy.insert(std::upper_bound(review.signedBy.begin(), review.signedBy.end(), signature.index),
                               signature.index);
      }
    }
  }
  return review.signedBy.size() - before;
}

namespace {

struct Combined {
  pp::core::ByteVector blob;
  pp::core::RelayCertificate certificate;
};

/** The certificate's bytes from `threshold` signatures, and the certificate its readers read from them. */
pp::Roe<Combined> combine(const CertificateReview &review, int64_t nowMs) {
  if (!review.complete()) {
    return pp::Error("Signed by " + std::to_string(review.signedBy.size()) + " of the " +
                     std::to_string(review.operation.threshold) + " operators it needs");
  }
  std::vector<pp::core::OperatorSignature> signatures;
  for (const uint32_t index : review.signedBy) {
    if (signatures.size() == review.operation.threshold) {
      break;
    }
    const auto it = std::find_if(review.operation.signatures.begin(), review.operation.signatures.end(),
                                 [&](const CertificateSignature &s) { return s.index == index; });
    auto typed = pp::core::TypedSignature(bytesOf(it->signature));
    if (!typed) {
      return typed.error();
    }
    signatures.push_back({.signer_index = static_cast<uint8_t>(index), .signature = typed.value()});
  }
  pp::core::ByteVector blob = pp::core::EncodeRelayCertificate(review.certificate, signatures);
  pp::core::RelayCertificateCheck check = pp::core::ReceiveRelayCertificate(blob, review.relayId, nowMs);
  if (!check.accepted()) {
    return pp::Error("The certificate does not read as its readers read it (" +
                     std::string(pp::core::RelayCertificateVerdictName(check.verdict)) + "): " + check.detail);
  }
  return Combined{std::move(blob), std::move(*check.certificate)};
}

} // namespace

pp::Roe<pp::core::RelayCertificate> combineRelayCertificate(const CertificateReview &review, int64_t nowMs) {
  auto combined = combine(review, nowMs);
  if (!combined) {
    return combined.error();
  }
  return std::move(combined.value().certificate);
}

pp::Roe<std::string> relayCertificateFileJson(const CertificateReview &review, int64_t nowMs) {
  auto combined = combine(review, nowMs);
  if (!combined) {
    return combined.error();
  }
  const std::string service = review.operation.serviceName.empty() ? "" : review.operation.serviceName + ", ";
  return pp::core::CertificateFileJson({.kind = pp::core::kCertificateKindRelay,
                                        .note = service + review.relayId.ToString() + ", sequence " +
                                                std::to_string(review.certificate.sequence),
                                        .certificate = std::move(combined.value().blob)});
}

pp::Roe<void> saveRelayCertificateFile(const CertificateReview &review, int64_t nowMs, const std::string &path) {
  auto json = relayCertificateFileJson(review, nowMs);
  if (!json) {
    return json.error();
  }
  return writeNewFile(path, json.value());
}

} // namespace apps

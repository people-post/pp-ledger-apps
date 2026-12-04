// The certificate operation file (projects/operator-app OP002): made from a relay certificate body, reviewed from its
// bytes, signed by holders apart from their vaults, merged, and combined into a certificate its readers accept. The
// bodies and the operators' keys are pp-specs' relay certificate vectors' (seeds 01…, 02…, 03…).
#include "core/CertificateOperation.h"
#include "core/people/card/SharedFile.h"
#include "TempDir.h"

#include "ledger/common/Utilities.h"
#include "common/ValueJson.h"
#include "crypto/MlDsa.h"
#include "crypto/SodiumUtil.h"

#include <gtest/gtest.h>

#include <fstream>
#include <iterator>

using namespace apps;

namespace {

/** The time the vector file's cases are read at (its `now_ms`): 2026-11-19. */
constexpr int64_t kNowMs = 1795046400000;

pp::common::Object vectors() {
  std::ifstream file(PP_RELAY_CERTIFICATE_VECTORS_PATH, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  return pp::common::TryParseObject(text).value_or(pp::common::Object{});
}

/** A vector case by name. */
const pp::common::Object *vectorCase(const pp::common::Object &file, const std::string &name) {
  if (const auto *cases = file.getArray("cases")) {
    for (const auto &value : cases->elements) {
      const auto *row = pp::common::asObject(value);
      if (row && row->getString("name") == name) {
        return row;
      }
    }
  }
  return nullptr;
}

/** An operator's key pair from the vector file's seed (one repeated byte). */
pp::crypto::MlDsaKeyPair operatorKey(uint8_t seed) {
  return pp::crypto::MlDsa::GenerateKeyPairFromSeed(pp::crypto::ByteVector(pp::crypto::kMlDsa65SeedBytes, seed)).value();
}

std::string text(const pp::crypto::ByteVector &bytes) { return std::string(bytes.begin(), bytes.end()); }

/** Three holders, each with their operator key (operators 1, 2, 3) in a vault of their own. */
struct Holders {
  test::TempDir dir;
  Vault vaults[3] = {Vault{dir / "one", KdfLimits::minimum()}, Vault{dir / "two", KdfLimits::minimum()},
                     Vault{dir / "three", KdfLimits::minimum()}};
  std::string keyIds[3];

  Holders() {
    for (int i = 0; i < 3; ++i) {
      EXPECT_TRUE(vaults[i].create("a passphrase for holder " + std::to_string(i)));
      const pp::crypto::MlDsaKeyPair pair = operatorKey(static_cast<uint8_t>(i + 1));
      keyIds[i] = vaults[i]
                      .importKey("Operator " + std::to_string(i + 1), Role::Operator, text(pair.secret_key),
                                 text(pair.public_key))
                      .value()
                      .id;
    }
  }
};

/** The body of vector case `name` (an accepted certificate). */
pp::core::RelayCertificateBody vectorBody(const std::string &name) {
  const auto file = vectors();
  const auto *row = vectorCase(file, name);
  EXPECT_NE(row, nullptr) << "the vector file has case " << name;
  const auto check =
      pp::core::ReceiveRelayCertificateB64(row ? row->getString("certificate_b64").value_or("") : "", pp::core::RelayId{}, kNowMs);
  EXPECT_TRUE(check.accepted()) << check.detail;
  return check.certificate->body;
}

/** The vector file's first certificate: sequence 1, the founding set (operators 1, 2, 3; 2 of them). */
pp::core::RelayCertificateBody firstBody() { return vectorBody("certificate_1"); }

TEST(CertificateOperationTest, ANewOperationNamesTheBodysRelayAndItsSetInForce) {
  const pp::core::RelayCertificateBody body = firstBody();
  auto operation = newRelayCertificateOperation(body, "Org relay — test", "first certificate", 1700000000);
  ASSERT_TRUE(operation) << operation.error().message;
  EXPECT_EQ(operation->kind, "relay-certificate");
  EXPECT_EQ(operation->serviceId, body.founding.Id().ToString());
  EXPECT_EQ(operation->threshold, body.founding.threshold);
  ASSERT_EQ(operation->publicKeys.size(), body.founding.keys.size());
  EXPECT_TRUE(operation->signatures.empty());
  // The file holds the body's own bytes, and comes back from its JSON the same.
  EXPECT_EQ(operation->body, text(pp::core::EncodeRelayCertificateBody(body)));
  auto again = certificateOperationFromJson(toJson(*operation));
  ASSERT_TRUE(again) << again.error().message;
  EXPECT_EQ(toJson(*again), toJson(*operation));
}

TEST(CertificateOperationTest, WhatIsSignedIsWhatTheReadersCheck) {
  const auto file = vectors();
  const auto *row = vectorCase(file, "certificate_1");
  ASSERT_NE(row, nullptr);
  auto review = reviewCertificateOperation(newRelayCertificateOperation(firstBody(), "relay", "", 0).value());
  ASSERT_TRUE(review) << review.error().message;
  EXPECT_EQ(pp::ledger::utl::sha256(certificateSigningMessage(*review)), row->getString("signed_bytes_sha256").value_or(""));
  EXPECT_EQ(certificateSequence(*review), 1u);
  EXPECT_FALSE(review->complete());
}

TEST(CertificateOperationTest, HoldersSignApartTheCopiesMergeAndTheCertificateReadsAccepted) {
  Holders holders;
  const pp::core::RelayCertificateBody body = firstBody();
  const CertificateOperation made = newRelayCertificateOperation(body, "Org relay — test", "", 0).value();
  const std::string path = holders.dir / "certificate.json";
  ASSERT_TRUE(saveCertificateOperation(made, path));

  // Holders 1 and 3 each open the file and sign their own copy, offline.
  std::vector<CertificateOperation> copies;
  for (int i : {0, 2}) {
    auto review = openCertificateOperation(path);
    ASSERT_TRUE(review) << review.error().message;
    const auto keys = holders.vaults[i].keys().value();
    ASSERT_EQ(certificateKeysToSign(*review, keys).size(), 1u);
    ASSERT_TRUE(signCertificateOperation(holders.vaults[i], holders.keyIds[i], *review));
    EXPECT_TRUE(certificateKeysToSign(*review, keys).empty());
    const std::string signedPath = holders.dir / ("signed-" + std::to_string(i) + ".json");
    ASSERT_TRUE(saveCertificateOperation(review->operation, signedPath));
    copies.push_back(loadCertificateOperation(signedPath).value());
  }

  // The coordinator merges the copies: two signers, the threshold.
  auto merged = openCertificateOperation(path);
  ASSERT_TRUE(merged);
  EXPECT_FALSE(combineRelayCertificate(*merged, kNowMs)) << "no signature yet";
  auto gained = addCertificateCopies(*merged, copies);
  ASSERT_TRUE(gained) << gained.error().message;
  EXPECT_EQ(*gained, 2u);
  EXPECT_TRUE(merged->complete());
  EXPECT_EQ(*addCertificateCopies(*merged, copies), 0u) << "a copy merged twice adds nothing";

  // The certificate made reads as pp-browser, pp-node and the relay read it: accepted, for the body's relay.
  auto certificate = combineRelayCertificate(*merged, kNowMs);
  ASSERT_TRUE(certificate) << certificate.error().message;
  EXPECT_EQ(certificate->relay_id.ToString(), made.serviceId);
  EXPECT_EQ(certificate->body, body);
  const auto read = pp::core::ReceiveRelayCertificateB64(certificate->ToBase64(), certificate->relay_id, kNowMs);
  EXPECT_TRUE(read.accepted()) << read.detail;

  // Shared as a `.ppcert` file (pp-specs FILES.md): the same certificate, read back as its readers read it.
  auto file = relayCertificateFileJson(*merged, kNowMs);
  ASSERT_TRUE(file) << file.error().message;
  auto shared = pp::core::ReadCertificateFile(*file);
  ASSERT_TRUE(shared) << shared.error().message;
  EXPECT_EQ(shared->kind, pp::core::kCertificateKindRelay);
  const auto fromFile = pp::core::ReceiveRelayCertificate(shared->certificate, certificate->relay_id, kNowMs);
  ASSERT_TRUE(fromFile.accepted()) << fromFile.detail;
  EXPECT_EQ(fromFile.certificate->body, body);
}

// After an operator-set change (operator 3's key replaced by operator 4's), the set in force signs: not the founding.
TEST(CertificateOperationTest, AfterASetChangeTheSetInForceSigns) {
  Holders holders;
  test::TempDir dir;
  Vault fourth{dir / "four", KdfLimits::minimum()};
  ASSERT_TRUE(fourth.create("operator four's passphrase"));
  const pp::crypto::MlDsaKeyPair four = operatorKey(4);
  const std::string fourId =
      fourth.importKey("Operator 4", Role::Operator, text(four.secret_key), text(four.public_key)).value().id;

  const pp::core::RelayCertificateBody body = vectorBody("with_set_change");
  ASSERT_EQ(body.changes.size(), 1u);
  auto review = reviewCertificateOperation(newRelayCertificateOperation(body, "relay", "", 0).value());
  ASSERT_TRUE(review) << review.error().message;
  EXPECT_EQ(review->operation.serviceId, body.founding.Id().ToString()) << "the relay id stays the founding set's";
  EXPECT_FALSE(signCertificateOperation(holders.vaults[2], holders.keyIds[2], *review)) << "operator 3 was replaced";
  ASSERT_TRUE(signCertificateOperation(fourth, fourId, *review));
  ASSERT_TRUE(signCertificateOperation(holders.vaults[1], holders.keyIds[1], *review));
  auto certificate = combineRelayCertificate(*review, kNowMs);
  ASSERT_TRUE(certificate) << certificate.error().message;
  EXPECT_EQ(certificate->set_in_force, body.changes.back().new_set);
}

TEST(CertificateOperationTest, AChangedFileIsRefused) {
  Holders holders;
  CertificateOperation made = newRelayCertificateOperation(firstBody(), "relay", "", 0).value();
  auto review = reviewCertificateOperation(made);
  ASSERT_TRUE(review);
  ASSERT_TRUE(signCertificateOperation(holders.vaults[0], holders.keyIds[0], *review));
  const CertificateOperation signedOne = review->operation;

  // The notes and the name are the coordinator's words: changing them changes nothing signed.
  CertificateOperation renamed = signedOne;
  renamed.serviceName = "another name";
  renamed.notes = "other notes";
  EXPECT_TRUE(reviewCertificateOperation(renamed));

  // The body: its signature no longer verifies (or it no longer parses).
  CertificateOperation body = signedOne;
  body.body[body.body.size() - 20] ^= 0x01;
  EXPECT_FALSE(reviewCertificateOperation(body));

  // The service it names must be the body's relay.
  CertificateOperation service = signedOne;
  service.serviceId = pp::core::RelayId::OfOperatorSet(pp::core::ByteVector{1, 2, 3}).ToString();
  EXPECT_FALSE(reviewCertificateOperation(service));

  // The signers must be the body's set in force.
  CertificateOperation signers = signedOne;
  signers.threshold = 1;
  EXPECT_FALSE(reviewCertificateOperation(signers));

  // A signature twice, or under another signer's index.
  CertificateOperation twice = signedOne;
  twice.signatures.push_back(twice.signatures.front());
  EXPECT_FALSE(reviewCertificateOperation(twice));
  CertificateOperation moved = signedOne;
  moved.signatures.front().index = (moved.signatures.front().index + 1) % 3;
  EXPECT_FALSE(reviewCertificateOperation(moved));
}

TEST(CertificateOperationTest, AKeyThatIsNoSignerOrHasSignedCannotSign) {
  Holders holders;
  test::TempDir other;
  Vault outsider{other / "vault", KdfLimits::minimum()};
  ASSERT_TRUE(outsider.create("an outsider's passphrase"));
  const std::string outsiderKey = outsider.generateKey("Not an operator", Role::Operator).value().id;

  auto review = reviewCertificateOperation(newRelayCertificateOperation(firstBody(), "relay", "", 0).value());
  ASSERT_TRUE(review);
  EXPECT_FALSE(signCertificateOperation(outsider, outsiderKey, *review));
  ASSERT_TRUE(signCertificateOperation(holders.vaults[1], holders.keyIds[1], *review));
  EXPECT_FALSE(signCertificateOperation(holders.vaults[1], holders.keyIds[1], *review));
}

TEST(CertificateOperationTest, ASecondBodyAtASequenceThisVaultSignedIsRefused) {
  Holders holders;
  const pp::core::RelayCertificateBody body = firstBody();
  auto first = reviewCertificateOperation(newRelayCertificateOperation(body, "relay", "", 0).value());
  ASSERT_TRUE(first);
  ASSERT_TRUE(signCertificateOperation(holders.vaults[0], holders.keyIds[0], *first));

  // The same sequence with another body (a later issued_at): readers would keep the first, so signing refuses.
  pp::core::RelayCertificateBody other = body;
  other.issued_at += 1000;
  auto second = reviewCertificateOperation(newRelayCertificateOperation(other, "relay", "", 0).value());
  ASSERT_TRUE(second);
  const auto refused = signCertificateOperation(holders.vaults[0], holders.keyIds[0], *second);
  ASSERT_FALSE(refused);
  EXPECT_NE(refused.error().message.find("sequence 1"), std::string::npos) << refused.error().message;

  // A fresh copy of the body it signed may be signed again (the same digest), and the log keeps one entry.
  auto again = reviewCertificateOperation(newRelayCertificateOperation(body, "relay", "", 0).value());
  ASSERT_TRUE(again);
  EXPECT_TRUE(signCertificateOperation(holders.vaults[0], holders.keyIds[0], *again));
  EXPECT_EQ(SigningLog::load(holders.vaults[0]).value().entries().size(), 1u);

  // The next sequence is a new body: allowed.
  pp::core::RelayCertificateBody next = other;
  next.sequence = 2;
  auto later = reviewCertificateOperation(newRelayCertificateOperation(next, "relay", "", 0).value());
  ASSERT_TRUE(later);
  EXPECT_TRUE(signCertificateOperation(holders.vaults[0], holders.keyIds[0], *later));
}

TEST(CertificateOperationTest, ANewerVersionOrAnotherKindIsNotRead) {
  const std::string json = toJson(newRelayCertificateOperation(firstBody(), "relay", "", 0).value());
  std::string newer = json;
  newer.replace(newer.find("\"version\": 1"), 12, "\"version\": 2");
  EXPECT_FALSE(certificateOperationFromJson(newer));
  std::string kind = json;
  kind.replace(kind.find("\"relay-certificate\""), 19, "\"node-certificate\"");
  EXPECT_FALSE(certificateOperationFromJson(kind));
  EXPECT_FALSE(certificateOperationFromJson("{\"format\": \"pp-ledger-operation\"}"));
}

} // namespace

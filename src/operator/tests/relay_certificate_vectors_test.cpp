// The relay certificate codec the operator app uses is pp-cpp-core's (projects/operator-app OP008; its network-free
// target, pp_lib_net_certificate). Built here, it
// reads pp-specs' frozen vectors (relay_certificate_vectors.json) with the verdict and outcome each case names, as
// pp-browser, pp-node and the relay read them.

#include "core/crypto/RelayId.h"
#include "core/net/certificate/RelayCertificate.h"

#include <common/Value.h>
#include <common/ValueJson.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace {

using pp::common::Array;
using pp::common::Object;
using pp::common::Value;

// The time every case is read at (the vector file's own: 2026-11-19T00:00:00Z).
constexpr int64_t kNowMs = 1795046400000;

Object ReadVectors() {
  std::ifstream file(PP_RELAY_CERTIFICATE_VECTORS_PATH, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  return pp::common::TryParseObject(text).value_or(Object{});
}

std::map<std::string, const Object*> ByName(const Array& cases) {
  std::map<std::string, const Object*> out;
  for (const Value& item : cases.elements) {
    if (const Object* row = pp::common::asObject(item)) {
      out[row->getString("name").value_or("")] = row;
    }
  }
  return out;
}

/** The verdict, and what a client does with the certificate asked at `asked_origin`, holding `held_b64`. */
std::pair<std::string, std::string> Read(const std::string& certificate_b64, const pp::core::RelayId& pinned,
                                         const std::string& asked_origin, const std::string& held_b64) {
  const pp::core::RelayCertificateCheck check = pp::core::ReceiveRelayCertificateB64(certificate_b64, pinned, kNowMs);
  const std::string verdict(pp::core::RelayCertificateVerdictName(check.verdict));
  if (!check.accepted()) {
    return {verdict, "refused"};
  }
  if (!check.certificate->Lists(asked_origin)) {
    return {verdict, "origin_not_listed"};
  }
  std::optional<pp::core::RelayCertificate> held;
  if (!held_b64.empty()) {
    pp::core::RelayCertificateCheck held_check = pp::core::ReceiveRelayCertificateB64(held_b64, pinned, kNowMs);
    EXPECT_TRUE(held_check.accepted()) << held_check.detail;
    held = std::move(held_check.certificate);
  }
  return {verdict, std::string(pp::core::RelayCertificateOfferName(
                       pp::core::CompareRelayCertificates(held ? &*held : nullptr, *check.certificate)))};
}

TEST(OperatorRelayCertificateVectorsTest, EveryCaseReadsAsItSays) {
  const Object file = ReadVectors();
  const Array* cases = file.getArray("cases");
  ASSERT_NE(cases, nullptr) << PP_RELAY_CERTIFICATE_VECTORS_PATH;
  ASSERT_FALSE(cases->elements.empty());
  const auto by_name = ByName(*cases);
  int accepted = 0;
  for (const auto& [name, row] : by_name) {
    const pp::core::RelayId pinned =
        pp::core::RelayId::Parse(row->getString("pinned_relay_id").value_or("")).value_or(pp::core::RelayId{});
    std::string held_b64;
    if (const auto held = row->getString("held")) {
      ASSERT_TRUE(by_name.contains(*held)) << name;
      held_b64 = by_name.at(*held)->getString("certificate_b64").value_or("");
    }
    const auto [verdict, outcome] = Read(row->getString("certificate_b64").value_or(""), pinned,
                                         row->getString("asked_origin").value_or(""), held_b64);
    EXPECT_EQ(verdict, row->getString("verdict").value_or("")) << name;
    EXPECT_EQ(outcome, row->getString("outcome").value_or("")) << name;
    accepted += verdict == "accepted" ? 1 : 0;
  }
  EXPECT_GT(accepted, 0) << "the file has cases a client accepts";
}

}  // namespace

#include "core/NoteText.h"

#include <gtest/gtest.h>

using namespace apps;

TEST(NoteTextTest, PlainTextIsShownTrimmed) {
  EXPECT_EQ(noteText("invoice 42"), "invoice 42");
  EXPECT_EQ(noteText("  rent, March  "), "rent, March");
  EXPECT_EQ(noteText("caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC"), "caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC");
  EXPECT_EQ(noteText(""), "");
  EXPECT_EQ(noteText("   "), "");
}

TEST(NoteTextTest, BytesThatAreNotPlainTextShowNothing) {
  EXPECT_EQ(noteText(std::string("a\0b", 3)), "");
  EXPECT_EQ(noteText("two\nlines"), "");
  EXPECT_EQ(noteText("\xFF\xFE"), "");                  // not UTF-8
  EXPECT_EQ(noteText("\xC0\xAF"), "");                  // an overlong form
  EXPECT_EQ(noteText("\xED\xA0\x80"), "");              // a surrogate
  EXPECT_EQ(noteText("\xF4\x90\x80\x80"), "");          // past U+10FFFF
  EXPECT_EQ(noteText("\xE2\x82"), "");                  // cut short
  EXPECT_EQ(noteText("pay \xE2\x80\xAE" "evil"), "");   // U+202E turns the text around it
  EXPECT_EQ(noteText("x\xE2\x81\xA6y"), "");            // U+2066
  EXPECT_EQ(noteText("\xC2\x85"), "");                  // a C1 control
  EXPECT_EQ(noteText("a\xE2\x81\xAA" "b"), "");            // U+206A, a deprecated format character
  EXPECT_EQ(noteText("a\xE2\x81\xAF" "b"), "");            // U+206F
  EXPECT_EQ(noteText("a\xEF\xBF\xB9" "b"), "");            // U+FFF9, an interlinear annotation mark
  EXPECT_EQ(noteText("a\xEF\xBF\xBB" "b"), "");            // U+FFFB
  EXPECT_EQ(noteText("a\xEF\xBF\xBC" "b"), "a\xEF\xBF\xBC" "b"); // U+FFFC, the object replacement character, shows
}

TEST(NoteTextTest, LongTextIsCutByCharactersNotBytes) {
  EXPECT_EQ(noteText("abcdefgh", 8), "abcdefgh");
  EXPECT_EQ(noteText("abcdefghi", 8), "abcdefg\xE2\x80\xA6");
  const std::string wide = "\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5"; // four 3-byte characters
  EXPECT_EQ(noteText(wide, 3), "\xE6\x97\xA5\xE6\x97\xA5\xE2\x80\xA6");
  EXPECT_EQ(noteText("abc def", 5), "abc\xE2\x80\xA6") << "no space before the cut mark";
}

TEST(NoteTextTest, NotesTheseAppsWriteAreNamed) {
  EXPECT_EQ(transferNote("pp-pay/1:AAAAAAAAAAAAAAAAAAAAAA"), "for a payment request");
  EXPECT_EQ(transferNote("pp-fee-round/1 3 1200 " + std::string(64, 'a')), "fee round 3");
  // Not quite either: shown as the text it is.
  EXPECT_EQ(transferNote("pp-pay/1:short"), "pp-pay/1:short");
  EXPECT_EQ(transferNote("pp-fee-round/1 3 1200 abc"), "pp-fee-round/1 3 1200 abc");
  EXPECT_EQ(transferNote("rent"), "rent");
  EXPECT_EQ(transferNote("two\nlines"), "");
}

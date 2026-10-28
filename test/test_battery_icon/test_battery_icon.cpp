#include <gtest/gtest.h>

#include <helpers/BatteryIcon.h>
#include <helpers/AdvertDataHelpers.h>
// Zdroják se vkládá jako v upstream testech (test_empty_contact_slots), ne přes
// build_src_filter -- jinak by ho test, který si ho vloží sám, měl dvakrát.
#include "helpers/AdvertDataHelpers.cpp"
#include <string.h>
#include <string>

// The whole budget rests on these being 3 bytes, not 4. Block elements and
// U+2600/U+26A1 are BMP; battery emoji are not, which is why they lost.
TEST(BatteryIcon, GlyphsAreThreeBytesAndThereAreEightLevels) {
  EXPECT_EQ(3u, strlen(BATT_ICON_MARKER));    // U+2600 sun, no variation selector
  EXPECT_EQ(3u, strlen(BATT_ICON_EXTERNAL));  // U+26A1 high voltage
  EXPECT_EQ(24u, strlen(BATT_ICON_LEVELS));   // 8 x 3 B
  EXPECT_EQ(8, mesh::battIconLevels());
  EXPECT_EQ(6u, mesh::battIconWidth());       // marker + one glyph
}

// Rozpočet teď hlásí BUILDER, ne kopie v BatteryIcon.h -- a to je celý smysl
// té změny: kopie nevěděla o FEAT1/FEAT2 a tvrdila by o 2-4 bajty víc.
TEST(BatteryIcon, BuilderReportsTheNameBudget) {
  EXPECT_EQ(31u, AdvertDataBuilder(ADV_TYPE_REPEATER).nameBudget());               // jen flagy
  EXPECT_EQ(23u, AdvertDataBuilder(ADV_TYPE_REPEATER, NULL, 50.4, 12.8).nameBudget());  // + lat/lon
}

TEST(BatteryIcon, BudgetShrinksWithFeatureWords) {
  AdvertDataBuilder b(ADV_TYPE_REPEATER, NULL, 50.4, 12.8);
  ASSERT_EQ(23u, b.nameBudget());
  b.setFeat1(0x1234);
  EXPECT_EQ(21u, b.nameBudget());
  b.setFeat2(0x5678);
  EXPECT_EQ(19u, b.nameBudget());
  // A tohle je ta chyba, kterou by stará kopie udělala: s FEAT1+FEAT2 by
  // 17bajtové jméno pořád hlásila jako vejde-se, a UTF-8 clamp by uřízl
  // kus glyfu.
  EXPECT_FALSE(mesh::battIconFits(strlen("mast-repeater-one"), b.nameBudget()));
}

// Rozpočet z builderu musí souhlasit s tím, co encodeTo() opravdu nechá.
TEST(BatteryIcon, BudgetAgreesWithEncoder) {
  for (int with_loc = 0; with_loc < 2; with_loc++) {
    AdvertDataBuilder b = with_loc ? AdvertDataBuilder(ADV_TYPE_REPEATER, NULL, 50.4, 12.8)
                                   : AdvertDataBuilder(ADV_TYPE_REPEATER);
    size_t budget = b.nameBudget();
    std::string name(budget, 'a');          // přesně na doraz
    b.setName(name.c_str());
    uint8_t app_data[MAX_ADVERT_DATA_SIZE];
    uint8_t len = b.encodeTo(app_data);
    AdvertDataParser p(app_data, len);
    ASSERT_TRUE(p.isValid());
    EXPECT_STREQ(name.c_str(), p.getName()) << "with_loc=" << with_loc;
  }
}

// The three deployed names, at 6 bytes of indicator.
TEST(BatteryIcon, FitsTheDeployedNames) {
  EXPECT_TRUE(mesh::battIconFits(strlen("mast-rpt-two"), 23));       // 12 + 6 = 18
  EXPECT_TRUE(mesh::battIconFits(strlen("mast-repeater-one"), 23));  // 17 + 6 = 23, exactly
  EXPECT_TRUE(mesh::battIconFits(strlen("mast-rpt-three.cz"), 23));  // 17 + 6 = 23, exactly
  EXPECT_FALSE(mesh::battIconFits(18, 23));                          // one byte over
}

TEST(BatteryIcon, DroppingPositionBuysEightBytes) {
  EXPECT_FALSE(mesh::battIconFits(strlen("tth-mast-repeater-one"), 23));   // 21 + 6 = 27
  EXPECT_TRUE(mesh::battIconFits(strlen("tth-mast-repeater-one"), 31));   // 31 B budget
}

// Every level must be the same width, or the name length would change with
// the charge and clients would rewrite the contact on each step.
TEST(BatteryIcon, EveryGlyphIsTheSameWidth) {
  char g[8];
  for (uint8_t i = 0; i < mesh::battIconLevels(); i++) {
    mesh::battIconGlyph(g, i);
    EXPECT_EQ(3u, strlen(g)) << "level " << (int)i;
  }
}

TEST(BatteryIcon, GlyphIndexIsClampedNotWrapped) {
  char lo[8], hi[8], over[8];
  mesh::battIconGlyph(lo, 0);
  mesh::battIconGlyph(hi, 7);
  mesh::battIconGlyph(over, 99);
  EXPECT_STREQ("▁", lo);
  EXPECT_STREQ("█", hi);
  EXPECT_STREQ(hi, over);            // clamped to the top, not wrapped to 0
}

TEST(BatteryIcon, LevelSpansTheScale) {
  const uint8_t n = 8;
  // No hysteresis here: check the raw mapping across the 3300..4200 scale.
  EXPECT_EQ(0, mesh::battIconLevel(0, 3300, 3300, 4200, n, 0));
  EXPECT_EQ(0, mesh::battIconLevel(0, 3200, 3300, 4200, n, 0));   // below scale
  EXPECT_EQ(7, mesh::battIconLevel(0, 4200, 3300, 4200, n, 0));
  EXPECT_EQ(7, mesh::battIconLevel(0, 4500, 3300, 4200, n, 0));   // above scale
  EXPECT_EQ(4, mesh::battIconLevel(0, 3750, 3300, 4200, n, 0));   // exactly on a boundary
  EXPECT_EQ(3, mesh::battIconLevel(0, 3749, 3300, 4200, n, 0));   // one mV below it
}

// From a cold start the climb loop has to reach the right level on its own.
TEST(BatteryIcon, ColdStartClimbsToTheRightLevel) {
  const uint8_t n = 8;
  // mast-repeater-one as measured: 3794 mV on the 3300..4200 scale.
  uint8_t lvl = mesh::battIconLevel(0, 3794, 3300, 4200, n, BATT_ICON_HYST_MV);
  EXPECT_EQ(3, lvl);   // step is 112 mV; 3794 sits in the 4th band
}

// Falls immediately, climbs only once clear of the boundary.
TEST(BatteryIcon, HysteresisIsAsymmetric) {
  // POZOR na typy: `const uint8_t n = 8, lo = 3300, ...` by dalo uint8_t VŠEM
  // a 3300/4200 by přeteklo na 228/104 -- funkce pak vrací 0 a test projde
  // pro nic. Stalo se to tady 21. 9. 2026.
  const uint8_t n = 8;
  const uint16_t lo = 3300, hi = 4200, hyst = 50;
  // Boundary into level 4 is 3300 + 4*900/8 = 3750.
  EXPECT_EQ(3, mesh::battIconLevel(3, 3749, lo, hi, n, hyst));   // just under
  EXPECT_EQ(3, mesh::battIconLevel(3, 3780, lo, hi, n, hyst));   // over, inside hysteresis
  EXPECT_EQ(4, mesh::battIconLevel(3, 3800, lo, hi, n, hyst));   // clear of it -> climbs
  EXPECT_EQ(4, mesh::battIconLevel(4, 3750, lo, hi, n, hyst));   // at boundary, holds
  EXPECT_EQ(3, mesh::battIconLevel(4, 3749, lo, hi, n, hyst));   // below -> drops at once
}

// The measured daily swing of a solar node under weak sun was 38-46 mV. The
// level must not follow sunrise and sunset.
TEST(BatteryIcon, SurvivesTheMeasuredDailySwing) {
  const uint8_t n = 8;
  const uint16_t lo = 3300, hi = 4200;
  // Park just under a boundary (3750) and swing +-23 mV around it all week.
  uint8_t lvl = mesh::battIconLevel(0, 3740, lo, hi, n, BATT_ICON_HYST_MV);
  const uint8_t settled = lvl;
  for (int day = 0; day < 7; day++) {
    lvl = mesh::battIconLevel(lvl, 3717, lo, hi, n, BATT_ICON_HYST_MV);
    EXPECT_EQ(settled, lvl) << "night, day " << day;
    lvl = mesh::battIconLevel(lvl, 3763, lo, hi, n, BATT_ICON_HYST_MV);
    EXPECT_EQ(settled, lvl) << "day, day " << day;
  }
}

TEST(BatteryIcon, DegenerateScalesDoNotDivideByZero) {
  EXPECT_EQ(0, mesh::battIconLevel(3, 3800, 4200, 3300, 8, 50));  // hi <= lo
  EXPECT_EQ(0, mesh::battIconLevel(3, 3800, 3300, 3300, 8, 50));  // empty span
  EXPECT_EQ(0, mesh::battIconLevel(3, 3800, 3300, 4200, 1, 50));  // single level
  EXPECT_EQ(7, mesh::battIconLevel(200, 4200, 3300, 4200, 8, 50));  // prev out of range
}

// End to end against the real encoder: a name sized to the budget keeps the
// indicator intact, and the parser on the far side reads it back byte for byte.
TEST(BatteryIcon, EncoderKeepsTheIndicatorOnAFittingName) {
  char glyph[8];
  mesh::battIconGlyph(glyph, 3);
  char name[40];
  snprintf(name, sizeof(name), "mast-repeater-one%s%s", BATT_ICON_MARKER, glyph);
  ASSERT_EQ(23u, strlen(name));

  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  AdvertDataBuilder builder(ADV_TYPE_REPEATER, name, 50.38, 12.82);
  uint8_t len = builder.encodeTo(app_data);

  AdvertDataParser parser(app_data, len);
  ASSERT_TRUE(parser.isValid());
  ASSERT_TRUE(parser.hasName());
  EXPECT_STREQ(name, parser.getName());
  EXPECT_TRUE(parser.hasLatLon());
}

// The failure mode we refuse to ship: one byte over and the clamp eats the
// indicator, leaving a name that looks fine and silently lost its state.
TEST(BatteryIcon, EncoderSilentlyDropsAnIndicatorThatDoesNotFit) {
  char glyph[8];
  mesh::battIconGlyph(glyph, 3);
  char name[48];
  snprintf(name, sizeof(name), "tth-mast-repeater-one%s%s", BATT_ICON_MARKER, glyph);
  ASSERT_EQ(27u, strlen(name));
  ASSERT_FALSE(mesh::battIconFits(strlen("tth-mast-repeater-one"), 23));

  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  AdvertDataBuilder builder(ADV_TYPE_REPEATER, name, 50.38, 12.82);
  uint8_t len = builder.encodeTo(app_data);

  AdvertDataParser parser(app_data, len);
  ASSERT_TRUE(parser.isValid());
  EXPECT_STREQ("tth-mast-repeater-one", parser.getName());  // indicator gone, no error
}

// Whatever the glyphs are changed to, they must survive `set name`'s filter.
TEST(BatteryIcon, GlyphsPassTheNameCharacterFilter) {
  EXPECT_TRUE(AdvertDataParser::isValidName(BATT_ICON_MARKER));
  EXPECT_TRUE(AdvertDataParser::isValidName(BATT_ICON_EXTERNAL));
  EXPECT_TRUE(AdvertDataParser::isValidName(BATT_ICON_LEVELS));
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

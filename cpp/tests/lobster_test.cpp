// Correctness proof on real data: the book rebuilt from the LOBSTER message file must match the
// LOBSTER orderbook file after every message, on every level that stayed inside the 10-level
// window (LOBSTER level-10 files do not carry messages for deeper levels). Skipped without data.
#include <gtest/gtest.h>
#include <fstream>
#include "mm/verify.hpp"
using namespace mm;

static void verify(const std::string& sym) {
    std::string dir = std::string(MM_DATA_DIR) + "/lobster/";
    std::string msg = dir + sym + "_2012-06-21_34200000_57600000_message_10.csv";
    std::string ob = dir + sym + "_2012-06-21_34200000_57600000_orderbook_10.csv";
    if (!std::ifstream(msg) || !std::ifstream(ob)) GTEST_SKIP() << "LOBSTER " << sym << " sample not cached";
    LobsterVerification v = verify_lobster(msg, ob, 10);
    ASSERT_GT(v.rows, 100000);
    EXPECT_EQ(v.windowed_mismatch_rows, 0) << sym << ": first mismatch at row " << v.first_windowed_mismatch;
    EXPECT_EQ(v.windowed_l1_match, v.rows);
    EXPECT_GE((double)v.strict_l1_match / (double)v.rows, 0.999);
}

TEST(LobsterReplay, AmznMatchesOrderbookFileAtEveryRow) { verify("AMZN"); }
TEST(LobsterReplay, MsftMatchesOrderbookFileAtEveryRow) { verify("MSFT"); }

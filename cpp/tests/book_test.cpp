#include <gtest/gtest.h>
#include "mm/book.hpp"
using namespace mm;

static Event ev(EvType t, Side s, Price px, Qty q, uint64_t id, Ts ts = 0) { return Event{ts, 0, t, s, px, q, id}; }

TEST(Book, AddReduceDeleteExecByOrderId) {
    Book b;
    EXPECT_TRUE(b.apply(ev(EvType::Add, Side::Bid, 1000, 50, 1)));
    EXPECT_TRUE(b.apply(ev(EvType::Add, Side::Bid, 1000, 30, 2)));
    EXPECT_TRUE(b.apply(ev(EvType::Add, Side::Ask, 1002, 70, 3)));
    EXPECT_EQ(b.level_qty(Side::Bid, 1000), 80);
    EXPECT_EQ(*b.best_bid(), 1000);
    EXPECT_EQ(*b.best_ask(), 1002);
    EXPECT_EQ(*b.mid2(), 2002);
    EXPECT_TRUE(b.apply(ev(EvType::Reduce, Side::Bid, 1000, 10, 1)));
    EXPECT_EQ(b.find(1)->qty, 40);
    EXPECT_EQ(b.level_qty(Side::Bid, 1000), 70);
    EXPECT_TRUE(b.apply(ev(EvType::Exec, Side::Bid, 1000, 40, 1)));
    EXPECT_EQ(b.find(1), nullptr);
    EXPECT_EQ(b.level_qty(Side::Bid, 1000), 30);
    EXPECT_TRUE(b.apply(ev(EvType::Delete, Side::Bid, 1000, 30, 2)));
    EXPECT_FALSE(b.best_bid().has_value());
    EXPECT_EQ(b.n_levels(Side::Bid), 0u);
    // duplicate id is ignored
    EXPECT_FALSE(b.apply(ev(EvType::Add, Side::Ask, 1002, 1, 3)));
    EXPECT_EQ(b.level_qty(Side::Ask, 1002), 70);
}

TEST(Book, ArrivalIndexIsQueueOrder) {
    Book b;
    b.apply(ev(EvType::Add, Side::Bid, 1000, 5, 10));
    b.apply(ev(EvType::Add, Side::Bid, 1000, 5, 11));
    b.apply(ev(EvType::Add, Side::Bid, 999, 5, 12));
    EXPECT_LT(b.find(10)->arrival, b.find(11)->arrival);
    EXPECT_LT(b.find(11)->arrival, b.find(12)->arrival);
    EXPECT_GT(b.next_arrival(), b.find(12)->arrival);
}

TEST(Book, UnknownIdsChargePhantomDepth) {
    Book b;
    b.seed_level(Side::Ask, 1002, 100);   // pre-session depth, ids unknown
    b.apply(ev(EvType::Add, Side::Ask, 1002, 20, 7));
    EXPECT_EQ(b.level_qty(Side::Ask, 1002), 120);
    EXPECT_TRUE(b.apply(ev(EvType::Exec, Side::Ask, 1002, 60, 999)));   // unknown id
    EXPECT_EQ(b.level_qty(Side::Ask, 1002), 60);
    EXPECT_EQ(b.unknown_id_events(), 1u);
    EXPECT_TRUE(b.apply(ev(EvType::Delete, Side::Ask, 1002, 40, 998)));
    EXPECT_EQ(b.level_qty(Side::Ask, 1002), 20);
    EXPECT_FALSE(b.apply(ev(EvType::Delete, Side::Ask, 5000, 40, 997)));  // level we never saw: no-op
    EXPECT_TRUE(b.apply(ev(EvType::Delete, Side::Ask, 1002, 20, 7)));
    EXPECT_EQ(b.n_levels(Side::Ask), 0u);
}

TEST(Book, ChangeSetsSize) {
    Book b;
    b.apply(ev(EvType::Add, Side::Bid, 1000, 50, 1));
    b.apply(ev(EvType::Change, Side::Bid, 1000, 20, 1));
    EXPECT_EQ(b.level_qty(Side::Bid, 1000), 20);
    b.apply(ev(EvType::Change, Side::Bid, 1000, 0, 1));
    EXPECT_EQ(b.find(1), nullptr);
    EXPECT_EQ(b.n_levels(Side::Bid), 0u);
}

TEST(Book, L2SetLevelAndTop) {
    Book b(false);
    b.apply(ev(EvType::SetLevel, Side::Bid, 100, 5, 0));
    b.apply(ev(EvType::SetLevel, Side::Bid, 99, 7, 0));
    b.apply(ev(EvType::SetLevel, Side::Bid, 101, 1, 0));
    b.apply(ev(EvType::SetLevel, Side::Ask, 103, 2, 0));
    auto t = b.top(Side::Bid, 2);
    ASSERT_EQ(t.size(), 2u);
    EXPECT_EQ(t[0], std::make_pair((Price)101, (Qty)1));
    EXPECT_EQ(t[1], std::make_pair((Price)100, (Qty)5));
    b.apply(ev(EvType::SetLevel, Side::Bid, 101, 0, 0));
    EXPECT_EQ(*b.best_bid(), 100);
    EXPECT_FALSE(b.apply(ev(EvType::Trade, Side::Bid, 100, 1, 0)));  // trades never touch an L2 book
}

#include "ImageLoadPolicy.h"
#include <catch2/catch_test_macros.hpp>

using namespace krkr::images;

TEST_CASE("image workers accept only bounded positive decimal settings") {
    REQUIRE(Option(nullptr, 2, 8) == 2);
    REQUIRE(Option("0", 2, 8) == 2);
    REQUIRE(Option("-2", 2, 8) == 2);
    REQUIRE(Option("9", 2, 8) == 2);
    REQUIRE(Option("4x", 2, 8) == 2);
    REQUIRE(Option("42949672960", 2, 8) == 2);
    REQUIRE(Option("1", 2, 8) == 1);
    REQUIRE(Option("8", 2, 8) == 8);
}

TEST_CASE("image demand preempts preload without reordering either lane") {
    Queues<int> q;
    q.prediction.push_back(0);
    q.For(Lane::Preload).push_back(1);
    q.For(Lane::Preload).push_back(2);
    q.For(Lane::Demand).push_back(3);
    q.For(Lane::Demand).push_back(4);
    REQUIRE(q.Take() == 3);
    REQUIRE(q.Take() == 4);
    REQUIRE(q.Take() == 1);
    REQUIRE(q.Take() == 2);
    REQUIRE(q.Take() == 0);
    REQUIRE(q.Empty());
}

TEST_CASE(
    "image frame budget limits callbacks and upload bytes independently") {
    FrameBudget budget{ 3, 100 };
    REQUIRE(budget.Admit(60));
    REQUIRE_FALSE(budget.Admit(41));
    REQUIRE(budget.Admit(40));
    REQUIRE_FALSE(budget.Admit(1));
    REQUIRE(budget.Admit(0));
    REQUIRE_FALSE(budget.Admit(0));
}

TEST_CASE(
    "image frame budget permits one oversized upload without starvation") {
    FrameBudget budget{ 4, 10 };
    REQUIRE(budget.Admit(0));
    REQUIRE(budget.Admit(100));
    REQUIRE_FALSE(budget.Admit(1));
    REQUIRE(budget.Admit(0));
    REQUIRE(budget.bytes == 0);
}

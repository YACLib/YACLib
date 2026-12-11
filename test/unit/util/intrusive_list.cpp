#include <yaclib/util/detail/intrusive_list.hpp>

#include <utility>

#include <gtest/gtest.h>

namespace test {
namespace {

TEST(IntrusiveList, PushFrontPushBack) {
  yaclib::detail::Node a;
  yaclib::detail::Node b;
  yaclib::detail::Node c;
  yaclib::detail::List list;
  EXPECT_TRUE(list.Empty());
  list.PushFront(b);
  list.PushFront(a);
  list.PushBack(c);
  EXPECT_EQ(&list.PopFront(), &a);
  EXPECT_EQ(&list.PopFront(), &b);
  EXPECT_EQ(&list.PopFront(), &c);
  EXPECT_TRUE(list.Empty());
}

TEST(IntrusiveList, Move) {
  yaclib::detail::Node a;
  yaclib::detail::List empty;
  yaclib::detail::List from_empty{std::move(empty)};
  EXPECT_TRUE(from_empty.Empty());
  from_empty.PushBack(a);
  yaclib::detail::List moved{std::move(from_empty)};
  EXPECT_TRUE(from_empty.Empty());
  EXPECT_EQ(&moved.PopFront(), &a);
  EXPECT_TRUE(moved.Empty());
}

}  // namespace
}  // namespace test

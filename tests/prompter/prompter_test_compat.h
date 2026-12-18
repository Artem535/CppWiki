#ifndef CPPWIKI_TESTS_PROMPTER_PROMPTER_TEST_COMPAT_H_
#define CPPWIKI_TESTS_PROMPTER_PROMPTER_TEST_COMPAT_H_

#include <cstdlib>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace cppwiki::testcompat {

struct Expectation {
  bool ok;
  std::string message;

  Expectation(bool condition, std::string text)
      : ok(condition), message(std::move(text)) {}

  Expectation(const Expectation&) = delete;
  auto operator=(const Expectation&) -> Expectation& = delete;

  ~Expectation() {
    if (!ok) {
      std::cerr << "FAIL: " << message << '\n';
      std::exit(EXIT_FAILURE);
    }
  }
};

template <typename T>
auto operator<<(Expectation& expectation, const T& value) -> Expectation& {
  std::ostringstream stream;
  stream << value;
  if (!expectation.ok) {
    expectation.message += " [" + stream.str() + "]";
  }
  return expectation;
}

template <typename T>
auto operator<<(Expectation&& expectation, const T& value) -> Expectation& {
  return expectation << value;
}

inline auto Registry() -> std::vector<void (*)()>& {
  static std::vector<void (*)()> tests;
  return tests;
}

struct Registrar {
  explicit Registrar(void (*test)()) {
    Registry().push_back(test);
  }
};

template <typename Left, typename Right>
auto CheckEqual(const Left& left, const Right& right, const char* expression) -> Expectation {
  if (left == right) {
    return Expectation(true, expression);
  }
  return Expectation(false, expression);
}

template <typename Left, typename Right>
auto CheckNotEqual(const Left& left, const Right& right, const char* expression)
    -> Expectation {
  return Expectation(!(left == right), expression);
}

template <typename Left, typename Right>
auto CheckLess(const Left& left, const Right& right, const char* expression) -> Expectation {
  return Expectation(left < right, expression);
}

template <typename Left, typename Right>
auto CheckLessEqual(const Left& left, const Right& right, const char* expression)
    -> Expectation {
  return Expectation(left <= right, expression);
}

template <typename Left, typename Right>
auto CheckGreater(const Left& left, const Right& right, const char* expression) -> Expectation {
  return Expectation(left > right, expression);
}

template <typename Left, typename Right>
auto CheckGreaterEqual(const Left& left, const Right& right, const char* expression)
    -> Expectation {
  return Expectation(left >= right, expression);
}

}  // namespace cppwiki::testcompat

#define CPPWIKI_TEST_CAT_IMPL(a, b) a##b
#define CPPWIKI_TEST_CAT(a, b) CPPWIKI_TEST_CAT_IMPL(a, b)

#define TEST(suite, name)                                                             \
  static void suite##_##name();                                                       \
  static const ::cppwiki::testcompat::Registrar CPPWIKI_TEST_CAT(registration_,      \
                                                                 suite##_##name)(   \
      suite##_##name);                                                                \
  static void suite##_##name()

#define TEST_F(fixture, name) TEST(fixture, name)

#define EXPECT_TRUE(condition) \
  ::cppwiki::testcompat::Expectation(static_cast<bool>(condition), #condition)
#define EXPECT_FALSE(condition) \
  ::cppwiki::testcompat::Expectation(!static_cast<bool>(condition), "!(" #condition ")")
#define ASSERT_TRUE(condition) EXPECT_TRUE(condition)
#define ASSERT_FALSE(condition) EXPECT_FALSE(condition)
#define EXPECT_EQ(left, right) \
  ::cppwiki::testcompat::CheckEqual((left), (right), #left " == " #right)
#define ASSERT_EQ(left, right) EXPECT_EQ(left, right)
#define EXPECT_NE(left, right) \
  ::cppwiki::testcompat::CheckNotEqual((left), (right), #left " != " #right)
#define ASSERT_NE(left, right) EXPECT_NE(left, right)
#define EXPECT_LT(left, right) \
  ::cppwiki::testcompat::CheckLess((left), (right), #left " < " #right)
#define EXPECT_LE(left, right) \
  ::cppwiki::testcompat::CheckLessEqual((left), (right), #left " <= " #right)
#define EXPECT_GT(left, right) \
  ::cppwiki::testcompat::CheckGreater((left), (right), #left " > " #right)
#define EXPECT_GE(left, right) \
  ::cppwiki::testcompat::CheckGreaterEqual((left), (right), #left " >= " #right)
#define ASSERT_LT(left, right) EXPECT_LT(left, right)
#define ASSERT_LE(left, right) EXPECT_LE(left, right)
#define ASSERT_GT(left, right) EXPECT_GT(left, right)
#define ASSERT_GE(left, right) EXPECT_GE(left, right)

#define EXPECT_THROW(statement, ExceptionType)                                         \
  do {                                                                                 \
    bool caught = false;                                                               \
    try {                                                                              \
      statement;                                                                       \
    } catch (const ExceptionType&) {                                                   \
      caught = true;                                                                   \
    } catch (...) {                                                                    \
    }                                                                                  \
    if (!caught) {                                                                     \
      std::cerr << "FAIL: expected " #ExceptionType " from " #statement << '\n';     \
      std::exit(EXIT_FAILURE);                                                         \
    }                                                                                  \
  } while (false)

#define CPPWIKI_TEST_MAIN()                                                            \
  int main() {                                                                         \
    for (const auto test : ::cppwiki::testcompat::Registry()) {                        \
      test();                                                                          \
    }                                                                                  \
    std::cout << "prompter tests passed\n";                                           \
    return EXIT_SUCCESS;                                                               \
  }

#endif  // CPPWIKI_TESTS_PROMPTER_PROMPTER_TEST_COMPAT_H_

#include "xiaote_can/packets.h"
#include <cassert>
#include <cstdio>
#include <time.h>
#include <initializer_list>

int main() {
  using namespace xiaote_can;
  unsigned checked = 0;
  for (int64_t day = 1577836800LL; day < 4102444800LL; day += 86400) {
    Reading sample{day + 12 * 3600 + 34 * 60 + 56, 1000, true, true};
    Packets packets;
    for (int offset : {0, 8}) {
    assert(encodeClock(sample, 8000, packets, offset));
    const time_t expected = sample.value + 7 + offset * 3600;
    struct tm utc{};
    assert(gmtime_r(&expected, &utc));
    assert(packets.clock[6] == utc.tm_year - 100);
    assert(packets.clock[7] == utc.tm_mon + 1);
    assert(packets.clock[8] == utc.tm_mday);
    assert(packets.clock[9] == utc.tm_hour);
    assert(packets.clock[10] == utc.tm_min);
    assert(packets.clock[11] == utc.tm_sec);
    assert(packets.clock[12] == xiaote_display::checksum(packets.clock, 12));
    }
    ++checked;
  }
  Packets packets;
  assert(!encodeClock({1577836799, 1000, true, true}, 1000, packets));
  assert(!encodeClock({4102444799, 1000, true, true}, 2000, packets));
  assert(!encodeClock({1704067200, 1000, true, true}, 31001, packets));
  assert(!encodeClock({1704067200, 1000, false, true}, 1000, packets));
  const auto check = [&](int64_t utc, unsigned year, unsigned month, unsigned day, unsigned hour,
                         unsigned minute, unsigned second, int offset = 0) {
    assert(encodeClock({utc, 1000, true, true}, 1000, packets, offset));
    assert(packets.clock[6] == year - 2000 && packets.clock[7] == month && packets.clock[8] == day);
    assert(packets.clock[9] == hour && packets.clock[10] == minute && packets.clock[11] == second);
  };
  check(1704038399, 2023, 12, 31, 15, 59, 59);
  check(1704038400, 2023, 12, 31, 16, 0, 0);
  check(1704038400, 2024, 1, 1, 0, 0, 0, 8);
  check(1709136000, 2024, 2, 28, 16, 0, 0);
  check(1709136000, 2024, 2, 29, 0, 0, 0, 8);
  check(1709222400, 2024, 3, 1, 0, 0, 0, 8);
  check(1704103200, 2024, 1, 1, 10, 0, 0);  // GMT+8 dial displays 18:00, not 02:00.
  check(1704103200, 2024, 1, 1, 18, 0, 0, 8); // GMT+0 dial calibration also displays 18:00.
  for (int dial = -12; dial <= 12; ++dial) {
    assert(encodeClock({1704103200, 1000, true, true}, 1000, packets, 8-dial));
    assert((int(packets.clock[9]) + dial + 24) % 24 == 18);
  }
  assert(!encodeClock({1704103200,1000,true,true},1000,packets,-5));
  assert(!encodeClock({1704103200,1000,true,true},1000,packets,21));
  printf("UTC and GMT+0 calibration matched libc for %u days; all 25 dial timezones display Beijing\n", checked);
}

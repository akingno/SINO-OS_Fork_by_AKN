#pragma once

// Match the entire zero-padded ext2 field.
inline bool pavonis_data_label(const unsigned char* field) {
  constexpr char expected[16] = "PAVO";
  for (unsigned i = 0; i < sizeof(expected); ++i) {
    if (field[i] != expected[i]) {
      return false;
    }
  }
  return true;
}

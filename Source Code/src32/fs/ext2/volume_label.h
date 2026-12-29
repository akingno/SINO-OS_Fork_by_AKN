#pragma once

// Match the entire zero-padded ext2 field. Existing workspaces keep their original label.
inline bool pavonis_data_label(const unsigned char* field) {
  constexpr char current[16] = "PAVO", previous[16] = "SINO";
  bool match = true, legacy = true;
  for (unsigned i = 0; i < 16; ++i) {
    match &= field[i] == current[i];
    legacy &= field[i] == previous[i];
  }
  return match || legacy;
}

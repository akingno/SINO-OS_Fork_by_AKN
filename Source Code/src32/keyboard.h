#ifndef PAVONIS_KEYBOARD_H
#define PAVONIS_KEYBOARD_H
#ifdef __cplusplus
extern "C" {
#endif
/* PS/2 set 1, US physical layout. Zero means a modifier/release, not text. */
#define KEY_SHIFT_PAGE_UP 0x349
#define KEY_SHIFT_PAGE_DOWN 0x351
int keyboard_decode(unsigned char scan);
#ifdef __cplusplus
}

// One IRQ producer, one consumer on the same CPU. Decode even on overflow:
// losing a release or an E0 prefix would corrupt later keystrokes.
struct KeyboardQueue {
  static constexpr unsigned Capacity = 512; // 1 KiB of decoded key storage.
  static_assert((Capacity & (Capacity - 1)) == 0 && Capacity);
  volatile unsigned head, tail, dropped;
  volatile unsigned short keys[Capacity];

  bool push(unsigned char scan) {
    const int key = keyboard_decode(scan);
    if (!key) { return false; }
    const unsigned pos = head;
    if (pos - tail == Capacity) {
      if (dropped != ~0u) { ++dropped; }
      return false;
    }
    keys[pos & (Capacity - 1)] = static_cast<unsigned short>(key);
    head = pos + 1;
    return true;
  }
  bool pending() const { return head != tail; }
  int read() {
    const unsigned pos = tail;
    if (pos == head) { return 0; }
    const int key = keys[pos & (Capacity - 1)];
    tail = pos + 1;
    return key;
  }
};
#endif
#endif

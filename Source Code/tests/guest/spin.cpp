// Minimal CPU-bound process for preemption and process-slot tests.
int main() {
  for (;;) __asm__ volatile("pause");
}

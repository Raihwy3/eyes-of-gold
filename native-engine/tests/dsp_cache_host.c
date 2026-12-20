#include "native_convert.h"
#include <stdlib.h>
#include <string.h>
static int progress(const char *stage, unsigned n, unsigned total) {
  (void)total;
  return !(getenv("CANCEL_DSP") && n >= 4 &&
           !strcmp(stage, "Encoding DSP audio"));
}
int main(int argc, char **argv) {
  return argc == 2 ? 1 - native_convert_dsp(argv[1], progress) : 3;
}

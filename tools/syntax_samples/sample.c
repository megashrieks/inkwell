#include <stdio.h>
#include <stdlib.h>
#include "config.h"

#define MAX_ITEMS 64
#define SQUARE(x) ((x) * (x))

/* A fixed-size queue of items.
   Pushes fail when it is full. */
typedef struct {
  int items[MAX_ITEMS];
  size_t head, tail;
  unsigned long long count;
} Queue;

enum Color { RED = 1, GREEN = 0x2, BLUE = 0b100 };

static inline int queue_push(Queue *q, int value) {
  if (q->count >= MAX_ITEMS) return -1;  // full
  q->items[q->tail] = value;
  q->tail = (q->tail + 1) % MAX_ITEMS;
  q->count++;
  return 0;
}

const char *names[] = {"zero", "one\n", "tab\there", NULL};

int main(int argc, char **argv) {
  Queue q = {0};
  double ratio = 3.25e-2;
  float scale = 1.5f;
  char c = 'x', nl = '\n';
  for (int i = 0; i < argc; ++i) {
    if (queue_push(&q, SQUARE(i)) != 0) {
      fprintf(stderr, "queue full at %d: %s\n", i, argv[i]);
      break;
    }
  }
  switch (q.count) {
    case 0: printf("empty\n"); break;
    default: printf("%llu items, ratio %f\n", q.count, ratio * scale);
  }
  #ifdef DEBUG
  puts("debug build");
  #endif
  return EXIT_SUCCESS;
}

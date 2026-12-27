#define _GNU_SOURCE
#include <errno.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

static int cmp_u64(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return x < y ? -1 : x > y;
}

int main(void) {
  struct perf_event_attr pe;
  memset(&pe, 0, sizeof(pe));
  pe.type = PERF_TYPE_SOFTWARE;
  pe.size = sizeof(pe);
  pe.config = PERF_COUNT_SW_CPU_CLOCK;
  pe.sample_period = 100;
  pe.sample_type = PERF_SAMPLE_IP;
  pe.wakeup_events = 64;
  pe.disabled = 1;
  pe.exclude_user = 1;
  pe.exclude_hv = 1;
  int fd = syscall(__NR_perf_event_open, &pe, 0, -1, -1, 0);
  if (fd < 0) {
    printf("perf_event_open errno=%d\n", errno);
    return 1;
  }
  const size_t pg = 4096, data_sz = 4u << 20;
  unsigned char *base = mmap(NULL, data_sz + pg, PROT_READ | PROT_WRITE,
                             MAP_SHARED, fd, 0);
  if (base == MAP_FAILED) return 2;
  ioctl(fd, PERF_EVENT_IOC_RESET, 0);
  ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
  for (int i = 0; i < 800000; i++) syscall(SYS_getuid);
  ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);

  struct perf_event_mmap_page *meta = (void *)base;
  unsigned char *data = base + pg;
  uint64_t head = meta->data_head, tail = meta->data_tail;
  __sync_synchronize();
  uint64_t *ips = calloc(131072, sizeof(*ips));
  size_t n = 0;
  while (tail < head && n < 131072) {
    size_t off = tail % data_sz;
    struct perf_event_header h;
    memcpy(&h, data + off, sizeof(h));
    if (h.size < sizeof(h) || tail + h.size > head) break;
    if (h.type == PERF_RECORD_SAMPLE && h.size >= sizeof(h) + 8) {
      memcpy(&ips[n], data + off + sizeof(h), 8);
      n++;
    }
    tail += h.size;
  }
  qsort(ips, n, sizeof(*ips), cmp_u64);
  printf("samples=%zu\n", n);
  size_t i = 0;
  while (i < n) {
    size_t j = i + 1;
    while (j < n && ips[j] == ips[i]) j++;
    printf("count=%zu ip=%016llx low21=%06llx\n", j - i,
           (unsigned long long)ips[i],
           (unsigned long long)(ips[i] & 0x1fffff));
    i = j;
  }
  return 0;
}

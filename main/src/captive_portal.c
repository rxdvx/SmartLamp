#include "captive_portal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include <string.h>

static void dns_hijack_task(void *arg) {
  int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock < 0) {
    vTaskDelete(NULL);
    return;
  }

  struct sockaddr_in addr = {0};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(53);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
    close(sock);
    vTaskDelete(NULL);
    return;
  }

  uint8_t q[256], r[300];
  while (1) {
    struct sockaddr_in client;
    socklen_t clen = sizeof(client);
    int n = recvfrom(sock, q, sizeof(q), 0, (struct sockaddr *)&client, &clen);
    if (n < 12 || n > 250)
      continue;

    int p = 12;
    while (p < n && q[p] != 0)
      p += q[p] + 1;
    p++;
    if (p + 4 > n)
      continue;
    uint16_t qtype = (q[p] << 8) | q[p + 1];

    memcpy(r, q, p + 4);
    r[2] = 0x81;
    r[3] = 0x80;
    r[6] = 0;
    r[7] = 0;
    r[8] = 0;
    r[9] = 0;
    int rlen = p + 4;

    if (qtype == 1) {
      r[7] = 1;
      r[rlen++] = 0xC0;
      r[rlen++] = 0x0C;
      r[rlen++] = 0x00;
      r[rlen++] = 0x01;
      r[rlen++] = 0x00;
      r[rlen++] = 0x01;
      r[rlen++] = 0;
      r[rlen++] = 0;
      r[rlen++] = 0;
      r[rlen++] = 0;
      r[rlen++] = 0;
      r[rlen++] = 4;
      r[rlen++] = 192;
      r[rlen++] = 168;
      r[rlen++] = 4;
      r[rlen++] = 1;
    } else {
      r[7] = 0;
    }

    sendto(sock, r, rlen, 0, (struct sockaddr *)&client, clen);
  }
}

void captive_portal_init(void) {
  xTaskCreate(dns_hijack_task, "dns_hijack", 4096, NULL, 3, NULL);
}
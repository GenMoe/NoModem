/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* lte_sockets: the LINK status page (components/stats_display), apart from the example: it follows the same events
 * with its own handlers, and adds the RADIO and SYSTEM pages. A display only with menuconfig "Status display";
 * the console's `stats` prints the pages either way. */
#include <stdio.h>

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "lte_netif.h"
#include "stats_display.h"

#include "status_page.h"

#ifdef CONFIG_LTE_NETIF_ALLOW_TX
#define TX_ALLOWED true
#else
#define TX_ALLOWED false
#endif

static volatile enum { WAITING, STARTED, SIGNING_IN, CONNECTED, DOWN, STOPPED } state;
static volatile unsigned attempt, fails;
static volatile int64_t since_us; /* the link with an address: when it came */
static volatile lte_ue_err_t last_reason;
static volatile bool ended, last_had_ip; /* ended: a sign-in or link has ended since start */
static esp_ip4_addr_t ip, dns;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void)arg;
	if (base != LTE_EVENT) {
		return;
	} else if (id == LTE_EVENT_STARTED) {
		state = STARTED;
	} else if (id == LTE_EVENT_CONNECTING) {
		const struct lte_event_connecting *e = data;
		attempt = e->attempt;
		fails = e->fails;
		state = SIGNING_IN;
	} else if (id == LTE_EVENT_CONNECTED) {
		const struct lte_event_connected *e = data;
		ip = e->ip;
		dns = e->dns;
		since_us = esp_timer_get_time();
		state = CONNECTED;
	} else if (id == LTE_EVENT_DISCONNECTED) {
		const struct lte_event_disconnected *e = data;
		last_reason = e->reason;
		last_had_ip = e->had_ip;
		ended = true;
		ip.addr = 0;
		state = DOWN;
	} else if (id == LTE_EVENT_STOPPED) {
		ip.addr = 0;
		state = STOPPED;
	}
}

static void page_link(struct stats_display_page *p)
{
	static const char *const titles[] = {"LINK idle", "LINK started", "LINK signing in", "LINK up", "LINK down",
					     "LINK stopped"};
	struct lte_netif_stats s;
	char t[16];
	lte_netif_stats(&s);
	snprintf(p->title, sizeof(p->title), "%s",
		 state == WAITING && !lte_netif_has_sim() ? "LINK no SIM" : titles[state]);
	stats_display_line(p, 0, "cell  %d MHz %s PCI %d", CONFIG_LTE_CELL_DL_MHZ,
			   stats_display_band(CONFIG_LTE_CELL_DL_MHZ), CONFIG_LTE_CELL_PCI);
	if (state == CONNECTED) {
		stats_display_line(p, 1, "addr  " IPSTR, IP2STR(&ip));
		stats_display_line(p, 2, "dns   " IPSTR, IP2STR(&dns));
		stats_display_duration(t, sizeof(t), (esp_timer_get_time() - since_us) / 1000000);
		stats_display_line(p, 3, "for   %s", t);
	} else if (state == SIGNING_IN) {
		stats_display_line(p, 1, "try   %u, %u failed before", attempt, fails);
	} else if (state == WAITING && !lte_netif_has_sim()) {
		stats_display_line(p, 1, "load: scripts/load_sim.py");
	}
	stats_display_line(p, 4, "signs %u, %u got an address", (unsigned)s.links, (unsigned)s.bearers);
	stats_display_line(p, 5, "pkts  up %u down %u", (unsigned)s.ul, (unsigned)s.dl);
	stats_display_line(p, 6, "drop  up %u down %u dup %u", (unsigned)s.ul_drop, (unsigned)s.dl_drop,
			   (unsigned)s.ul_dup);
	if (ended && state != CONNECTED) {
		stats_display_line(p, 7, "last  %s", last_had_ip ? "link ended" : lte_ue_err_text(last_reason));
	}
	stats_display_line(p, 8, "TX    %s", TX_ALLOWED ? "allowed (lab build)" : "off in this build");
}

static void fill(int page, struct stats_display_page *p)
{
	(void)page;
	page_link(p);
}

static const struct stats_display_app app = {
	.name = "lte_sockets", .pages = 1, .fill = fill, .tx = TX_ALLOWED,
};

void status_page_start(void)
{
	esp_event_handler_instance_register(LTE_EVENT, ESP_EVENT_ANY_ID, on_event, NULL, NULL);
	const esp_err_t err = stats_display_start(&app);
	if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) ESP_LOGW("lte_sockets", "display: %s", esp_err_to_name(err));
}

void status_page_print(int (*print)(const char *fmt, ...))
{
	stats_display_print(&app, print);
}

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* lte_sockets: the status pages (status_page.c). */
#ifndef STATUS_PAGE_H_
#define STATUS_PAGE_H_

/* Follow the LTE events and start the display, if the build has one. After the default event loop exists. */
void status_page_start(void);

/* Every page as text (the console's `stats`). */
void status_page_print(int (*print)(const char *fmt, ...));

#endif

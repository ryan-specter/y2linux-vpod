/* SPDX-License-Identifier: GPL-3.0-only */

/* The stock Games and Apps list event slot (0x0899c8a8) is owned by YouTube
 * Music (patched directly in DRAM without consuming a RepriseOS raw hook slot)
 * to open its own page for "youtube-music"; for the Get More package row
 * ("get-more") it calls the service below on the extension-manager extension. */

#ifndef APPS_LIST_H
#define APPS_LIST_H

#define APPS_LIST_ID_YOUTUBE "youtube-music"
#define APPS_LIST_ID_GET_MORE "get-more"

struct apps_list_service {
    /* Open Get More's page. Runs on the UI task, like the list event hook. */
    void (*open_get_more)(void);
};

#endif /* APPS_LIST_H */

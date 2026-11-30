/*
libspnavdev - USB HID 6dof device handling (through hidapi)
Copyright (C) 2021 Peter Ruevski <dpr@ruevs.com>

This file is part of the libspnavdev library.

The libspnavdev library is free software; you can redistribute it and/or
modify it under the terms of the GNU Lesser General Public License as
published by the Free Software Foundation; either version 3 of the
License, or (at your option) any later version.

The libspnavdev library is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
Lesser General Public License for more details.

You should have received a copy of the GNU Lesser General Public
License along with the libspnavdev library; if not, see
<https://www.gnu.org/licenses/>.
*/

#ifdef HAVE_CONFIG_H
#include "config.h"
#else
/* assume hidapi */
#define HAVE_HIDAPI
#endif

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>

#include "dev.h"

#if defined(HAVE_HIDAPI) || defined(HAVE_WEBHIDAPI)

#if defined(HAVE_HIDAPI)
#include "hidapi.h"
/* hidapi 0.12 and later can open devices shared on macOS */
#if defined(__APPLE__) && defined(HID_API_VERSION) && defined(HID_API_MAKE_VERSION)
#if HID_API_VERSION >= HID_API_MAKE_VERSION(0, 12, 0)
#define SHARED_OPEN
#include "hidapi_darwin.h"
#endif
#endif
#elif defined(HAVE_WEBHIDAPI)
#include "webhidapi.h"
#endif

#define max_num_btn 48
#define max_buf_size 80

static const size_t oldposrotreportsize = 7;
static const size_t newposrotreportsize = 13;
static const int axis_max = 511;
static const int axis_min = -512;
static const int axis_deadz = 0;

typedef struct spnav_hid {
    unsigned char btn[max_num_btn];
    unsigned char buf[max_buf_size];
    int motion[6];
    size_t reportsize;
} tspnav_hid;

typedef enum { O = 0, N = 1 } oldnewreport;
typedef struct {
    uint16_t vid;
    uint16_t pid;
    oldnewreport posrotreport;   // Old (two reports) or New (single report) positon and rotation data
    const char* name;
    const char* pn;     // "P/N:" part number "Part No." from the label or box
    int nbuttons;
    const char* const bnames[32];
} dev_info;

static const dev_info devinfo[] = {
    {0x046d, 0xc603, O, "SpaceMouse Plus XT USB" ,          "Plus XT-USB",11, {"1", "2", "3", "4", "5", "6", "7", "8", "*", "L", "R"}},  // Side button names? "L" "R"? "Magellan SpaceMouse" in serdev.c calls them "+" and "-" respectively.
    {0x046d, 0xc605, O, "CadMan USB",                       "",            4, {"1", "2", "3", "4"}},  // Buttons order? Names? "CadMan3 USB" on the label // Tested working
    {0x046d, 0xc606, O, "SpaceMouse Classic USB",           "",            8, {"1", "2", "3", "4", "5", "6", "7", "8"}},  // Manual says 11 is the * reported?
    {0x046d, 0xc621, O, "SpaceBall 5000 USB",               "SB5000 USB", 12, {"1", "2", "3", "4", "5", "6", "7", "8", "9", "A", "B", "C"}},  // Tested working
    {0x046d, 0xc623, O, "SpaceTraveler USB",                "",            8, {"1", "2", "3", "4", "5", "6", "7", "8"}},  // Tested working
    {0x046d, 0xc625, O, "SpacePilot",                       "SP1 USB",    21, {"1", "2", "3", "4", "5", "6", "T", "L", "R", "F", "ESC", "ALT", "SHIFT", "CTRL", "FIT", "PANEL", "+", "-", "Dom", "3D Lock", "Config"}},  // IBM "(P) P/N: 60K9206", "(P) FRU P/N: 4K9204" Tested working
    {0x046d, 0xc626, O, "SpaceNavigator",                   "3DX-700028",  2, {"MENU", "FIT"} },  // also "3DX-600027" "3DX-600028" "3DX-600029"? "SpaceNavigator USB" on the label
    {0x046d, 0xc627, O, "SpaceExplorer",                    "3DX-700026", 15, {"1", "2", "T", "L", "R", "F", "ESC", "ALT", "SHIFT", "CTRL", "FIT", "PANEL", "+", "-", "2D"}},  // Also "3DX-600029"? "3DX-600025" both "SpaceExplorer USB" "DLZ-3DX-700026 (B)" on the other side,  "Part No. 3DX-700026" on the box  // Tested working
    {0x046d, 0xc628, O, "SpaceNavigator for Notebooks",     "3DX-700034",  2, {"MENU", "FIT"}},
    {0x046d, 0xc629, O, "SpacePilot Pro",                   "3DX-700036", 31,       {"MENU", "FIT", "T", "L", "R", "F", "B", "BK", "Roll +", "Roll -", "ISO1", "ISO2", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "ESC", "ALT", "SHIFT", "CTRL", "Rot", "Pan/Zoom", "Dom", "+", "-"}},
    {0x046d, 0xc62b, O, "SpaceMouse Pro",                   "3DX-700040", 27/*15*/, {"Menu", "FIT", "T",  "", "R", "F",  "",   "", "Roll +",       "",     "",     "", "1", "2", "3", "4",  "",  "",  "",  "",  "",   "", "ESC", "ALT", "SHIFT", "CTRL", "Rot"}},   // < ReportID>16  < Mask>00001000  LongPressButton_13 LongPressButton_14 LongPressButton_15 <Mask>00008000 LongPressButton_16
    {0x046d, 0xc640, O, "NuLOOQ",                           "",            5, {""}},  // Logitech Amazon First Available December 19, 2005  From https://github.com/microdee/UE4-SpaceMouse/blob/3584fab85147a7806c15040b5625ddb07414bbcb/Source/SpaceMouseReader/Private/SpaceMouseReader.cpp#L26
    {0x256f, 0xc62c, N, "LIPARI",                           "",           22,       {"MENU", "FIT", "T", "L", "R", "F", "B", "BK", "Roll +", "Roll -", "ISO1", "ISO2", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"}},
    {0x256f, 0xc62e, N, "SpaceMouse Wireless (cabled)",     "3DX-700043",  2, {"MENU", "FIT"}},  // 3DX-700066 3DX-600044?
    {0x256f, 0xc62f, N, "SpaceMouse Wireless Receiver",     "3DX-700043",  2, {"MENU", "FIT"}},  // 3DX-700066 3DX-600044?
    {0x256f, 0xc631, N, "SpaceMouse Pro Wireless (cabled)", "3DX-700075", 27/*15*/, {"MENU", "FIT", "T",  "", "R", "F",  "",   "", "Roll +",       "",     "",     "", "1", "2", "3", "4",  "",  "",  "",  "",  "",   "", "ESC", "ALT", "SHIFT", "CTRL", "Rot"}},  // < ReportID>16 < Mask > 00001000  LongPressButton_13 LongPressButton_14 LongPressButton_15 <Mask>00008000 LongPressButton_16    3DX-600047
    {0x256f, 0xc632, N, "SpaceMouse Pro Wireless Receiver", "3DX-700075", 27/*15*/, {"MENU", "FIT", "T",  "", "R", "F",  "",   "", "Roll +",       "",     "",     "", "1", "2", "3", "4",  "",  "",  "",  "",  "",   "", "ESC", "ALT", "SHIFT", "CTRL", "Rot"}},  // < ReportID>16 < Mask > 00001000  LongPressButton_13 LongPressButton_14 LongPressButton_15 <Mask>00008000 LongPressButton_16    3DX-600047
    {0x256f, 0xc633, N, "SpaceMouse Enterprise",            "3DX-700056", 31/*31*/, {"MENU", "FIT", "T",  "", "R", "F",  "",   "", "Roll +",       "", "ISO1",     "", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "ESC", "ALT", "SHIFT", "CTRL", "Rot"}},   // report1C  ENTER, DELETE, 11, 12, V1, V2, V3, TAB, SPACE    < ReportID>16  < Mask>00001000  LongPressButton_13 LongPressButton_14 LongPressButton_15 <Mask>00008000 LongPressButton_16   // 3DX-600051
    {0x256f, 0xc635, O, "SpaceMouse Compact",               "3DX-700059",  2, {"MENU", "FIT"}},
    {0x256f, 0xc636, O, "SpaceMouse Module",                "",            0, {""}},   // ??
    {0x256f, 0xc652, N, "SpaceMouse Universal Receiver",    "3DX-700069",  0, {""}},
};

static const unsigned num_known_devs = sizeof(devinfo)/sizeof(devinfo[0]);

static int usbdev_init(struct spndev* dev, const unsigned type);
static void usbdev_close(struct spndev* dev);
static int usbdev_read(struct spndev* dev, union spndev_event* evt);
static int usbdev_parse_O(struct spndev* dev, union spndev_event* evt);
static int usbdev_parse_N(struct spndev* dev, union spndev_event* evt);
static int usbdev_setcallback(struct spndev* dev, spndev_callback callback);
static void usbdev_setled(struct spndev* dev, int led);
static int usbdev_getled(struct spndev* dev);
static void usbdev_calibrate(struct spndev* dev);
static inline void usbdev_parsebuttons(const struct spndev* dev, union spndev_event* evt, const unsigned char* report);
static inline void checkrange(const struct spndev* dev, const int val, int i);
static void SpacePilotLCDSetBl(struct spndev* dev, int state);
static int SpacePilotLCDGetBl(struct spndev* dev);
static void SpacePilotLCDWrite(struct spndev* dev, int state);

#ifdef _WIN32
#define VID_PID_REV_FORMAT_STR "VID 0x%0.4hX PID 0x%0.4hX REV 0x%0.4hX"
#else
#define VID_PID_REV_FORMAT_STR "VID 0x%0.4hX PID 0x%0.4hX REV 0x%0.4hX"
#endif

int spndev_usb_open(struct spndev *dev, const char *devstr, uint16_t vend, uint16_t prod)
{
    int err = -1;
    struct hid_device_info* deviceinfos;

    memset(dev, 0, sizeof(*dev));

#if defined(SHARED_OPEN)
    /* Open shared, so the device still works in other programs and alongside the vendor driver.
     * hid_init sets exclusive opening, so it comes first; it does nothing once hidapi is set up. */
    hid_init();
    hid_darwin_set_open_exclusive(0);
#endif

    if (devstr) {
        /* Make a list of specific devices */
        deviceinfos = hid_enumerate(vend, prod);
        if (!deviceinfos) {
            fprintf(stderr, "USB HID device " VID_PID_REV_FORMAT_STR " not found\n", vend, prod, 0);
            return -1;
        }
    } else {
        /* Make a list of all HID devices */
        deviceinfos = hid_enumerate(0, 0);
        if (!deviceinfos) {
            fprintf(stderr, "No USB HID devices found\n");
            return -1;
        }
    }

    struct hid_device_info* cinfo = deviceinfos;

    unsigned devidx = 0;
    unsigned hididx = 0;
    char opened = 0;

    /* Try to open the first known device */
    while (cinfo && !opened)
    {
        char pidmatch = 0;
        char vidmatch = 0;
        /* Loop through the found HID devices */
        for (devidx = 0; devidx < num_known_devs; ++devidx)
        {
            /* Searching for a match with one of our known devices */
            if (devinfo[devidx].vid == cinfo->vendor_id) {
                vidmatch = 1;
                if (devinfo[devidx].pid == cinfo->product_id)
                {
                    pidmatch = 1;
                    hid_device* hiddev = hid_open_path(cinfo->path);
                    if (hiddev) {
                        size_t name_length;
                        wchar_t* prod_str = cinfo->product_string;

                        if (!(dev->path = strdup(cinfo->path))) {
                            fprintf(stderr, "spndev_open: Failed to allocate device path\n");
                            goto cleanup;
                        }

                        // The length of the multibyte encoding of the device name + 1 for the 0
                        name_length = (size_t)-1;
                        if (prod_str) {
                            name_length = wcsrtombs(0, (const wchar_t**)&prod_str, 0, 0);
                        }
                        if (name_length == (size_t)-1) {
                            // No name, or one the current locale cannot encode
                            if (!(dev->name = strdup(devinfo[devidx].name))) {
                                fprintf(stderr, "spndev_open: Failed to allocate device name\n");
                                goto cleanup;
                            }
                        } else {
                            if (!(dev->name = (char*)calloc(1, name_length + 1))) {
                                fprintf(stderr, "spndev_open: Failed to allocate device name\n");
                                goto cleanup;
                            }
                            name_length = wcsrtombs(dev->name, (const wchar_t**)&prod_str, name_length + 1, 0);
                        }

                        if (-1 == hid_set_nonblocking(hiddev, 1)) {
                            fprintf(stderr, "spndev_open: Failed to set non-blocking HID mode.\n");
                            goto cleanup;

                        }
                        dev->internal_id = hididx;
                        dev->handle = (void*)hiddev;
                        dev->fd = -1;   // No file descriptor to wait on; poll spndev_process
                        dev->usb_vendor = cinfo->vendor_id;
                        dev->usb_product = cinfo->product_id;
                        opened = 1;
                        err = 0;    // Success
                        fprintf(stderr, "Opened USB device %ls %ls " VID_PID_REV_FORMAT_STR " %s\n", cinfo->manufacturer_string, cinfo->product_string, cinfo->vendor_id, cinfo->product_id, cinfo->release_number, cinfo->path);
                        break;
                    }
                    else {
                        fprintf(stderr, "Could not open USB device %ls %ls " VID_PID_REV_FORMAT_STR " %s\n", cinfo->manufacturer_string, cinfo->product_string, cinfo->vendor_id, cinfo->product_id, cinfo->release_number, cinfo->path);
                    }
                }
            }
        }

        /* 3Dconnexion devices once used Logitech's vendor ID, so pass over the vendor's devices
         * that say they are something other than a multi-axis controller, such as a mouse receiver */
        char other_kind = (0 != cinfo->usage_page) && !(1 == cinfo->usage_page && 8 == cinfo->usage);
        if (vidmatch && !pidmatch && !other_kind) {
            fprintf(stderr, "Found unsupported USB device %ls %ls " VID_PID_REV_FORMAT_STR " %s\n",
                     cinfo->manufacturer_string, cinfo->product_string, cinfo->vendor_id, cinfo->product_id, cinfo->release_number, cinfo->path);
            fprintf(stderr, "Usage Page: %#.2hx, Usage ID: %#.2hx\n", cinfo->usage_page, cinfo->usage);
            if (1 == cinfo->usage_page && 8 == cinfo->usage) {
                fprintf(stderr, "The device seems to be a \"Multi - axis Controller\". Please report it.\n");
            }
        }

        cinfo = cinfo->next;
        hididx++;
    }


cleanup:
    hid_free_enumeration(deviceinfos);

    if (-1 != err) {
        if (-1 == (err = usbdev_init(dev, devidx))) {
            fprintf(stderr, "spndev_open: failed to initialize device structure\n");
        }
    }

    if (-1 == err) {
        usbdev_close(dev);
    }

    return err;
}

static int usbdev_init(struct spndev* dev, const unsigned type)
{
    int i;
    static const char* axnames[] = { "Tx", "Ty", "Tz", "Rx", "Ry", "Rz" };

    dev->num_axes = 6;
    dev->num_buttons = devinfo[type].nbuttons;

    if (!(dev->drvdata = calloc(1, sizeof(tspnav_hid)))) {
        fprintf(stderr, "spndev_open: failed to allocate HID buffer\n");
        return -1;
    }

    if (!(dev->aprop = (struct axisprop*)malloc(dev->num_axes * sizeof * dev->aprop))) {
        return -1;
    }
    if (!(dev->bn_name = (const char **)malloc(dev->num_buttons * sizeof * dev->bn_name))) {
        return -1;
    }

    for (i = 0; i < 6; i++) {
        dev->aprop[i].name = axnames[i];
        dev->aprop[i].maxval = axis_max;
        dev->aprop[i].minval = axis_min;
        dev->aprop[i].deadz = axis_deadz;
    }
    for (i = 0; i < dev->num_buttons; i++) {
        dev->bn_name[i] = devinfo[type].bnames[i];
    }

    dev->close = usbdev_close;
    dev->read = usbdev_read;
    if (O == devinfo[type].posrotreport) {
        ((tspnav_hid*)dev->drvdata)->reportsize = oldposrotreportsize;
    } else if (N == devinfo[type].posrotreport) {
        ((tspnav_hid*)dev->drvdata)->reportsize = newposrotreportsize;
    } else {
        // WTF?
    }
    dev->setcallback = usbdev_setcallback;
    dev->getled = usbdev_getled;
    dev->setled = usbdev_setled;
    dev->calibrate = usbdev_calibrate;
    if((dev->usb_vendor == devinfo[5].vid) && (dev->usb_product == devinfo[5].pid)) {   // ToDo: The constant 5 here is an ugly hack
        /* The device is a SpacePilot USB. Connect the LCD support functions. */
        dev->setlcdbl = SpacePilotLCDSetBl;
        dev->getlcdbl = SpacePilotLCDGetBl;
        dev->writelcd = SpacePilotLCDWrite;
    }
    return 0;
}

static void usbdev_close(struct spndev *dev) {
    if (dev) {
        hid_close((hid_device*)dev->handle);
        free(dev->name);
        free(dev->path);
        free(dev->drvdata);
        free(dev->aprop);
        free((void *)dev->bn_name);
    }

}

// Read and parse positon and rotation data
static int usbdev_read(struct spndev* dev, union spndev_event* evt)
{
    evt->type = SPNDEV_NONE;
    unsigned char* buffer = ((tspnav_hid*)dev->drvdata)->buf;

    int len = hid_read((hid_device*)dev->handle, buffer, ((tspnav_hid*)dev->drvdata)->reportsize);
    if (len < 0) {
        return -1;  // The device is gone, e.g. unplugged
    }
    if (len > 0) {
        if (oldposrotreportsize == ((tspnav_hid*)dev->drvdata)->reportsize) {
            usbdev_parse_O(dev, evt);
        }
        else {
            usbdev_parse_N(dev, evt);
        }
    }
    return evt->type;
}

#if defined(HAVE_WEBHIDAPI)
static void usbdev_callback(unsigned char* data, size_t length, void* uptr) {
    struct spndev* dev = (struct spndev*)uptr;
    union spndev_event evt;
    tspnav_hid* hid = (tspnav_hid*)dev->drvdata;
    size_t copy_length;

    evt.type = SPNDEV_NONE;
    if (!hid) {
        return;
    }

    copy_length = length < hid->reportsize ? length : hid->reportsize;
    memset(hid->buf, 0, hid->reportsize);
    memcpy(hid->buf, data, copy_length);

    if (oldposrotreportsize == hid->reportsize) {
        usbdev_parse_O(dev, &evt);
    }
    else {
        usbdev_parse_N(dev, &evt);
    }

    if (evt.type != SPNDEV_NONE && dev->callback) {
        dev->callback(evt, dev->uptr);
    }
}
#endif


// Parse "Old" (two reports) style positon and rotation data
static int usbdev_parse_O(struct spndev* dev, union spndev_event* evt)
{
    evt->type = SPNDEV_NONE;
    tspnav_hid* hid = (tspnav_hid*)dev->drvdata;
    unsigned char *buffer = hid->buf;

    switch (buffer[0]) {
    case 0:
        for (size_t i = 0; i < ((tspnav_hid*)dev->drvdata)->reportsize; ++i) {
            printf("%x", buffer[i]);
        }
        break;

    case 1:   // Translation
        evt->type = SPNDEV_MOTION;
        for (int i = 0; i < 3; ++i) {
            hid->motion[i] = *(int16_t*)(buffer + 1 + 2 * i);
            checkrange(dev, hid->motion[i], i);
        }
        memcpy(evt->mot.v, hid->motion, sizeof hid->motion);
        break;

    case 2:   // Rotation
        evt->type = SPNDEV_MOTION;
        for (int i = 0; i < 3; ++i) {
            hid->motion[i + 3] = *(int16_t*)(buffer + 1 + 2 * i);
            checkrange(dev, hid->motion[i + 3], i);
        }
        memcpy(evt->mot.v, hid->motion, sizeof hid->motion);
        break;
    case 3:  // Buttons
        usbdev_parsebuttons(dev, evt, buffer);
        break;

    default:
        for (size_t i = 0; i < ((tspnav_hid*)dev->drvdata)->reportsize; ++i) {
            printf("%x", buffer[i]);
        }
        break;
    }
    return evt->type;
}

// Parse "New" (single report) style positon and rotation data
static int usbdev_parse_N(struct spndev* dev, union spndev_event* evt)
{
    evt->type = SPNDEV_NONE;
    tspnav_hid* hid = (tspnav_hid*)dev->drvdata;
    unsigned char* buffer = hid->buf;

    switch (buffer[0]) {
    case 0:
        for (size_t i = 0; i < ((tspnav_hid*)dev->drvdata)->reportsize; ++i) {
            printf("%x", buffer[i]);
        }
        break;

    case 1:   // Translation & Rotation
        evt->type = SPNDEV_MOTION;
        for (int i = 0; i < 6; ++i) {
            hid->motion[i] = *(int16_t*)(buffer + 1 + 2 * i);
            checkrange(dev, hid->motion[i], i);
        }
        memcpy(evt->mot.v, hid->motion, sizeof hid->motion);
        break;

    case 3:  // Buttons
        usbdev_parsebuttons(dev, evt, buffer);
        break;

    default:
        for (size_t i = 0; i < ((tspnav_hid*)dev->drvdata)->reportsize; ++i) {
            printf("%x", buffer[i]);
        }
        break;
    }
    return evt->type;
}

static int usbdev_setcallback(struct spndev* dev, spndev_callback callback) {
#if defined(HAVE_WEBHIDAPI)
    (void)callback;
    return hid_set_callback((hid_device*)dev->handle, usbdev_callback, (void *)dev);
#else
    (void)dev;
    (void)callback;
    return -1;
#endif

}

static void usbdev_setled(struct spndev *dev, int led)
{
    /* The LED report is 4. The second byte is the LED state. It is a bit mask.
     * 0 means all LEDs off. Most 3Dconnexion devices have a single LED under the
     * 3D "cap/hat". That LED is controlled by bit 0.
     *
     * "CadMan USB" has four LEDs under the four buttons. They are mapped as follows:
     *
     * BIT       LED under button
     * 0 (0x01)  3 (left of hat)
     * 1 (0x02)  4 (right of hat)
     * 2 (0x04)  1 (top left of hat)
     * 3 (0x08)  2 (top right of hat)
     *
     * Thus 0x0F would turn on all four LEDs. */
    const unsigned char led_report[2] = {4, (unsigned char)led};
    hid_write((hid_device*)dev->handle, led_report, sizeof(led_report));
    dev->led = led;
}

static int usbdev_getled(struct spndev *dev)
{
    return dev->led;
}

static void usbdev_calibrate(struct spndev* dev)
{
    const unsigned char calibrate_report[2] = { 7, 0 };
    hid_send_feature_report((hid_device*)dev->handle, calibrate_report, sizeof(calibrate_report));
}

static inline void usbdev_parsebuttons(const struct spndev* dev, union spndev_event* evt, const unsigned char *report) {
    unsigned char* btn = ((tspnav_hid*)dev->drvdata)->btn;
    int ii = 0;
    for (int j = 0; j < 6; j++)
    {
        for (int k = 0; k < 8; k++)
        {
            if ((1 << k & (unsigned char)*(report + 1 + j)) > 0) {
                if (!btn[ii]) {
                    evt->type = SPNDEV_BUTTON;
                    evt->bn.press = 1;
                    evt->bn.num = ii;
                    btn[ii] = 1;
                }
            }
            else {
                if (btn[ii]) {
                    evt->type = SPNDEV_BUTTON;
                    evt->bn.press = 0;
                    evt->bn.num = ii;
                    btn[ii] = 0;
                }
            }
            ii++;
        }
    }
}

static inline void checkrange(const struct spndev* dev, const int val, int i) {
    if (dev->aprop[i].maxval < val) {
        fprintf(stderr, "Too high %i\n", val);
    } else if (dev->aprop[i].minval > val) {
        fprintf(stderr, "Too low %i\n", val);
    }
}

/*****************************************/
/* SpacePilot SP1 USB LCD screen support */
/* The function names are intentionally  */
/* in a different style.                 */
#define SP_RPT_ID_LCD_POS 0x0c
#define SP_RPT_ID_LCD_DATA 0x0d
#define SP_RPT_ID_LCD_DATA_PACK 0x0e
#define SP_RPT_ID_LCD_BACKLIGHT 0x10
#define SP_X_RES 240u
#define SP_Y_RES 8u // 64 rows but packed in vertical bytes

/*
 * Sets the position at which subsequent bits will be filled.
 * Note that row is one of 8 rows of 8 bit tall columns.
 * There is a problem if you try to start after column 120.
 */
static void SpacePilotLCDStartPos(struct spndev* dev, unsigned char column, unsigned char row) {
    /* https://forum.3dconnexion.com/viewtopic.php?f=19&t=1095
        Post by jwick » Wed Aug 29, 2007 8 : 14 am
        Hello mew,

            There was a small problem in an earlier version of the SP firmware where requests to
        start drawing at any column after 120 resulted in starting at the next column to the right.
        That was fixed quite a while ago.I wouldn't worry about it.

        Ruevs:
            My SpacePilot has this problem. Essentially positioning to colum 120 does not work.
        The writing starts on column 121. It is possible to write to column 120 by starting at
        e.g. 119 and writing a packet, which can write up to 7 columns properly.

        The bug seems to come from the fact that the LCD seems to be constructed from 4 segments
        in a 2*2 grid.
            [         ][         ]
            [         ][         ]
        Column 120 is the first column of the second segments of the LCD and perhaps there is an
        off by one error in the firmware code that handles "LCD_POS".
        
        If the problem is to be avoided the driver needs to know the firmware version - I do not
        know how to read it. In addition it needs to know the version before which the problem
        exists and apply a workaround conditionally.

        Perhaps I will install an older version of the official driver and sniff the USB bus to
        see if and how it reads the firmware version.
    */
    unsigned char lcd_pos_report[4];

    // Set start position
    lcd_pos_report[0] = SP_RPT_ID_LCD_POS;
    lcd_pos_report[1] = row;           // 0-7
    lcd_pos_report[2] = column;        // 0-239
    lcd_pos_report[3] = 0;

    // Send the buffer to the device
    hid_send_feature_report((hid_device*)dev->handle, lcd_pos_report, 3/*sizeof(lcd_pos_report)*/);
} 

/* 
 * Write packed data to the screen. This is faster than the "normal" writing below.
 */
static void SpacePilotLCDWritePacked(struct spndev* dev,
                                     unsigned char count1, unsigned char pattern1,
                                     unsigned char count2, unsigned char pattern2,
                                     unsigned char count3, unsigned char pattern3) {
    /*
    The packed structure is a count, value structure. You can have up to 3 values that can be
    repeated up to 255 times. Of course, there are only 240 columns per row. This can fill patterns
    or empty space quickly. We make extensive use of this packet, testing all data to see if it is
    more efficient to send it packed before sending it unpacked. This is the relevant data
    structure.
    typedef struct PackedDataState
    {
        int count[3]; // Count of each pattern in the data array
        unsigned char bits[3]; // Up to 3 patterns of data bytes
    } PackedDataState;

    ruevs: The structure is not quite right. The counts and patterns are interleaved. See the code.
    */
    unsigned char buffer[7];

    buffer[0] = SP_RPT_ID_LCD_DATA_PACK;
    buffer[1] = count1;
    buffer[2] = pattern1;
    buffer[3] = count2;
    buffer[4] = pattern2;
    buffer[5] = count3;
    buffer[6] = pattern3;
    hid_send_feature_report((hid_device*)dev->handle, buffer, 7);
}

/*
 * Fill/clear screen quickly using packed data.
 * pattern could be different from 0x00 or 0xFF
*/
static void SpacePilotLCDFill(struct spndev* dev, unsigned char pattern) {
    unsigned char row;
    for(row = 0; row < 8; ++row) {
        SpacePilotLCDStartPos(dev, 0, row);
        SpacePilotLCDWritePacked(dev, SP_X_RES, pattern, 0, 0, 0, 0);
    }
}

/*
 * ToDo:
 * This will be the function for writing to the LCD.
 * Right now it is just test code to excercise the low levels.
 * The signature will change.
 */
static void SpacePilotLCDWrite(struct spndev* dev, int state) {
    unsigned char col, row;
    unsigned char buffer[8];

    SpacePilotLCDFill(dev, state);

    for(row = 0; row < 8; ++row) {
        for(col = 1; col < 240; col += 7) {
            unsigned char c;
            SpacePilotLCDStartPos(dev, col, row);

            buffer[0] = SP_RPT_ID_LCD_DATA;
            if(dev->led) {
                buffer[1] = 1;
                for(c = 1; c < 7; ++c) {
                    buffer[c + 1] = buffer[c] | (1 << (c));
                }
            } else {
                for(c = 0; c < 7; ++c) {
                    buffer[c + 1] = col + c;
                }
            }
            hid_send_feature_report((hid_device*)dev->handle, buffer, 8);
        }
    }

    /* Test for the column 120 writing problem described in SpacePilotLCDStartPos */
    buffer[0] = SP_RPT_ID_LCD_DATA;
    buffer[1] = 0x80;
    for(int c = 1; c < 7; ++c) {
        buffer[c + 1] = buffer[c] | (0x80 >> (c));
    }

    SpacePilotLCDStartPos(dev, 119, 0);
    hid_send_feature_report((hid_device*)dev->handle, buffer, 8);

    SpacePilotLCDStartPos(dev, 120, 0);
    hid_send_feature_report((hid_device*)dev->handle, buffer, 8);

    SpacePilotLCDStartPos(dev, 121, 0);
    hid_send_feature_report((hid_device*)dev->handle, buffer, 8);
}

/*
 * Turn the backlight on or off.
 */
static void SpacePilotLCDSetBl(struct spndev* dev, int state) {
    /* The LCD backlight packet is : 0x10, 0x02
                buffer[0] = 0x10;
                buffer[1] = 0x00; // On
                buffer[1] = 0x02; // Off
    */
    unsigned char buffer[2];
    buffer[0] = SP_RPT_ID_LCD_BACKLIGHT;
    buffer[1] = (state) ? 0x00 : 0x02;
    hid_send_feature_report((hid_device*)dev->handle, buffer, 2);

    dev->lcdbl = state;
}

/*
 * Get the backlight state.
 */
static int SpacePilotLCDGetBl(struct spndev* dev) {
    return dev->lcdbl;
} 

/* SpacePilot SP1 USB LCD screen support */
/*****************************************/

#else

int spndev_usb_open(struct spndev *dev, const char *devstr, uint16_t vend, uint16_t prod) {
    fprintf(stderr, "HIDAPI support not compiled in.\n");
    return -1;
}

#endif

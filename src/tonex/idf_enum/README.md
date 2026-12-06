# ESP-IDF USB host enumerator, with a larger descriptor limit

`enum.c` and the private headers next to it are ESP-IDF v5.5.5's
`components/usb` (tag v5.5.5, commit b774170ff46, the version the pinned
Arduino core's `libusb.a` is built from), Apache-2.0, unchanged except for one
line in `enum.c`: `ENUM_CTRL_TRANSFER_MAX_DATA_LEN` is 2048 instead of
`CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE` (256 in the core's build).

Why: the ToneX One's configuration descriptor is larger than 256 bytes, and
the enumerator rejects it ("Configuration descriptor larger than control
transfer max length"). The setting is compiled into the core's prebuilt
libraries. This file defines every symbol of the library's `enum.c.obj`, so
the linker takes this one and never pulls the library's.

Updating the core: copy `components/usb/enum.c` and `private_include/{enum,
hcd,hub,usb_private,usbh}.h` from the core's ESP-IDF tag, reapply the one-line
change, and update the version check at the top of `enum.c` (it stops the
build on a mismatch, as the headers must match the library's structures).

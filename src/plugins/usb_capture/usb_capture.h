#ifndef NEXUS_USB_CAPTURE_H
#define NEXUS_USB_CAPTURE_H

/* Register pspcap USB driver (call from module_start, safe no-op if unavailable) */
void usb_capture_module_init(void);

/* Enable or disable USB streaming worker thread (safe to toggle from menu/config) */
int  usb_capture_set_enabled(int enabled);
int  usb_capture_is_enabled(void);
int  usb_capture_is_attached(void);

/* Called from Nexus display hook right after frame present/render (zero extra syscall hook!) */
void usb_capture_on_flip(void *topaddr, int stride, int pixelformat);

/* Called from Nexus audio_hooks when PCM block is output (2-insn fast path when OFF) */
void usb_capture_on_audio(const void *pcm, int frames, int channels, int rate);

/* Clean shutdown on module_stop / module_reboot_before */
void usb_capture_shutdown(void);

#endif /* NEXUS_USB_CAPTURE_H */

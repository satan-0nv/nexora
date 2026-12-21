/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef NEXORA_CONFIG_H
#define NEXORA_CONFIG_H

/*
 * Build-time constants. Meson may override NX_PCI_IDS_PATH with
 * -DNX_PCI_IDS_PATH=... (see meson_options.txt); the path is resolved
 * under the system root like every other absolute path.
 */

#ifndef NX_PCI_IDS_PATH
#define NX_PCI_IDS_PATH "/usr/share/hwdata/pci.ids"
#endif

#ifndef NX_VERSION
#define NX_VERSION "0.2.0-dev"
#endif

#endif /* NEXORA_CONFIG_H */

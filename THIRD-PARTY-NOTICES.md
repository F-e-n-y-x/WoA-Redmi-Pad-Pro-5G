# Third-party notices

The code written for this project is MIT licensed (see `LICENSE`). Files that carry their own license header keep that
license. The following third-party work is used or included:

| Component | Where | License |
|---|---|---|
| [Mesa](https://gitlab.freedesktop.org/mesa/mesa) (Turnip, Zink, freedreno, d3d10umd) | `drivers/umd/patches/`, `drivers/turnip/`, built `ruanumd.dll` | MIT (see Mesa's `docs/license.rst`) |
| [Project Silicium / Mu-Silicium](https://github.com/Project-Silicium) | `uefi/` patches, ACPI templates in `acpi/` | BSD-2-Clause-Patent |
| [Project Aloha](https://github.com/Project-Aloha) | 24H2 GPT errata recipe (`tools/gpt-errata-*`) | see upstream |
| [UniXNU](https://github.com/UniXNU) | PMIC reboot-to-fastboot logic (`uefi/BootResetCore.h`) | see upstream |
| [Vulkan-Tools](https://github.com/KhronosGroup/Vulkan-Tools) | `drivers/turnip/patches/vulkan-tools-mingw-user32.patch` | Apache-2.0 |

Reference only (no code copied): the Linux kernel Qualcomm drivers (SCM, SMEM, SMP2P, GLINK, remoteproc, IPA) and
[libqmi](https://gitlab.freedesktop.org/mobile-broadband/libqmi) were read to learn message and memory layouts.

**Not included:** Qualcomm, Xiaomi and Microsoft drivers, firmware and Windows media. They are not redistributable here;
extract them from your own device or from the vendor's packages.

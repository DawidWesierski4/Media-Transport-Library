# CI cache packaging effort

## Scope

The Linux build workflow stores seven independently keyed components under
`.local_install`. This document estimates the work to replace or supplement those
cache entries with installable DEB or RPM packages produced by CI.

The estimates are engineering days. They include package metadata, staged package
creation, dependency declarations, install and uninstall checks in a clean container,
and CI artifact publication. They do not include package repository hosting, signing
key management, distribution certification, vulnerability-response work, or support
for more than one Linux distribution and architecture.

Keep in mind those are uninterupted work days wchich is next to imposible in small
team where CI outages and client requests need to be handled by team with less than
10 people.

## Cached components

| Cache entry | Current cached payload                                                         | Required by | Recommended package output                                      | DEB effort          | RPM effort          | Legal effort |
|-------------|--------------------------------------------------------------------------------|-------------|-----------------------------------------------------------------|---------------------|---------------------|--------------|
| `dpdk`      | Libraries, PMDs, headers, tools, and `libdpdk.pc`                              | e8**        | `mtl-dpdk` and `mtl-dpdk-devel`                                 | Medium, 8-10 days   | Medium, 8-12 days   |              |
| `mtl`       | Libraries, headers, metadata, apps, tests, plugins, MtlManager, and RxTxApp    | i22* e8**   | `mtl`, `mtl-devel`, `mtl-tools`, and optionally `mtl-tests`     | Medium, 8-10 days   | Medium, 8-10 days   |              |
| `jpegxs`    | SVT-JPEG-XS runtime and development files plus the MTL bridge plugin           | N/A         | `svt-jpeg-xs-mtl` and a `-devel` split                          | Medium, 6-8 days    | Medium, 6-10 days   |              |
| `ffmpeg`    | Pinned FFmpeg tools and libraries with MTL and JPEG XS integration             | N/A         | `mtl-ffmpeg` and `mtl-ffmpeg-devel`                             | Medium, 8-12 days   | Medium, 8-12 days   |              |
| `gstreamer` | MTL GStreamer elements and test-tool shared objects                            | N/A         | `gstreamer1.0-mtl` and optionally `gstreamer1.0-mtl-tests`      | Medium, 6-8 days    | Medium, 6-8 days    |              |
| `plugins`   | `libst_plugin_st22_avcodec.so`                                                 | N/A         | `mtl-plugin-st22-avcodec`                                       | Low, 2-4 days       | Low, 2-4 days       |              |
| `ice`       | Patched `ice.ko`, keyed by kernel and architecture                             | e8**        | Kernel-versioned `mtl-ice-kmod`                                 | High, 14-20 days    | High, 16-20 days    |              |

## Component considerations

### Package boundary by NIC family

**Argument for the I225 package path:** I225 clients can use the released
`libmtl.so` package without the MTL-patched ICE driver or MTL-patched DPDK build.
The I225 uses the IGC device path, not ICE or IAVF. Its host-networking path uses
the Linux in-tree `igc` driver, and its DPDK path uses the standard user-space
DPDK `igc` PMD. Therefore, the only MTL-owned binary package required for this
client class is the MTL runtime package. The package must still declare a
compatible `libdpdk` dependency; "MTL only" means that no separately maintained
MTL DPDK or kernel-driver package is required.

**Argument for the E800 package path:** E810, E825, E830, and E835 clients use
the ICE/IAVF path and need the full matched package set listed above. The MTL DPDK
patches provide the required ICE/IAVF behavior, including queue rate-limit support.
The patched `ice.ko` lets the physical function grant the required QoS capability
to virtual functions. A distribution's in-tree ICE driver can bring up the link
and carry ordinary traffic, but it does not provide the Kahawai VF rate-limiter
contract used by MTL hardware pacing. Installing only `libmtl.so` on these systems
would therefore produce an incomplete and unsupported hardware-pacing stack.

DPDK is a user-space dependency in both paths. There is no standard `dpdk.ko` to
package; `vfio-pci` is the in-tree kernel module normally used to bind a device for
the DPDK datapath. The separately packaged kernel module in this proposal is the
patched ICE driver for E800-series hardware.

# libtorrent-rasterbar (BitTorrent input for VLC)

LIBTORRENT_VERSION := 2.0.11
LIBTORRENT_URL := $(GITHUB)/arvidn/libtorrent/releases/download/v$(LIBTORRENT_VERSION)/libtorrent-rasterbar-$(LIBTORRENT_VERSION).tar.gz

PKGS += libtorrent
ifeq ($(call need_pkg,"libtorrent-rasterbar >= 2.0.6"),)
PKGS_FOUND += libtorrent
endif

$(TARBALLS)/libtorrent-rasterbar-$(LIBTORRENT_VERSION).tar.gz:
	$(call download_pkg,$(LIBTORRENT_URL),libtorrent)

.sum-libtorrent: libtorrent-rasterbar-$(LIBTORRENT_VERSION).tar.gz

libtorrent: libtorrent-rasterbar-$(LIBTORRENT_VERSION).tar.gz .sum-libtorrent
	$(UNPACK)
	$(MOVE)

DEPS_libtorrent = boost

.libtorrent: libtorrent toolchain.cmake
	$(CMAKECLEAN)
	$(HOSTVARS_CMAKE) $(CMAKE) \
		-Dbuild_tests=OFF -Dbuild_examples=OFF -Dbuild_tools=OFF \
		-Dpython-bindings=OFF -Dencryption=OFF \
		-DBOOST_ROOT="$(PREFIX)" -DBoost_NO_SYSTEM_PATHS=ON
	+$(CMAKEBUILD)
	$(CMAKEINSTALL)
	touch $@

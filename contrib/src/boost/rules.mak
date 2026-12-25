# Boost (header-only installation, used by libtorrent-rasterbar)

BOOST_VERSION := 1.87.0
BOOST_VERSION_UNDER := $(subst .,_,$(BOOST_VERSION))
BOOST_URL := https://archives.boost.io/release/$(BOOST_VERSION)/source/boost_$(BOOST_VERSION_UNDER).tar.gz

$(TARBALLS)/boost_$(BOOST_VERSION_UNDER).tar.gz:
	$(call download_pkg,$(BOOST_URL),boost)

.sum-boost: boost_$(BOOST_VERSION_UNDER).tar.gz

boost: UNPACK_DIR=boost_$(BOOST_VERSION_UNDER)
boost: boost_$(BOOST_VERSION_UNDER).tar.gz .sum-boost
	$(UNPACK)
	$(MOVE)

# libtorrent >= 2.0 only needs Boost headers (Boost.System is header-only
# since 1.69), so install the headers without building the compiled libs.
.boost: boost
	$(RM) -Rf $(PREFIX)/include/boost
	mkdir -p $(PREFIX)/include
	cp -R $</boost $(PREFIX)/include
	touch $@

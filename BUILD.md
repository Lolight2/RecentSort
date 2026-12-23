# Building RecentSort 0.4.0-rc6

Use Linux or WSL with PSPDEV and PSPSDK. Add `$PSPDEV/bin` to your PATH. Run `make` from the source directory to build `RecentSort.prx`.

For the host tests, install GCC and GNU Make. Run `make -f Makefile.host test`.

The same build serves both drives. Copy `RecentSort.prx` as `RecentSortMS0.prx` for the card or `RecentSortEF0.prx` for Go internal storage. See [the guide](GUIDE.md) for setup.

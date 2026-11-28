# Usage: GW_SH=/path/to/gw_sh.exe make
# Individual projects can be built with, for example, "make rescue".
PROJECTS := ptrs-m1 ptrs-m3 ptrs-m4 ptrs-m4p trs-io-m1 trs-io-m3 rescue
DEST := ../../../esp/fpga

.PHONY: all $(PROJECTS)

all: $(PROJECTS)
	@set -e; for project in $(PROJECTS); do \
		name=$$(printf '%s' "$$project" | tr '-' '_'); \
		cp "$$project/impl/gowin-cli/impl/pnr/$$name.bin" "$(DEST)/$$name.bin"; \
	done

$(PROJECTS):
	@set -e; \
	if [ -z "$$GW_SH" ]; then \
		echo "GW_SH must point to the Gowin shell executable" >&2; exit 1; \
	fi; \
	gw_sh="$$GW_SH"; \
	if [ ! -f "$$gw_sh" ] && command -v wslpath >/dev/null 2>&1; then \
		case "$$gw_sh" in [A-Za-z]:[\\/]* ) gw_sh=$$(wslpath -u "$$gw_sh");; esac; \
	fi; \
	echo "Building $@"; \
	cd "$@" && "$$gw_sh" ../build.tcl

# LAST SIGNAL — top-level entry points.
#
#   make test     every host test: portable vital core, platform/devsim, bench, UI model
#                 (needs cc, make, python3, node; no QNX SDP required)
#   make qnx      cross-build all QNX 8.0 programs (needs: source ~/qnx800/qnxsdp-env.sh)
#   make replay   recompute the published results from the committed raw target data
#   make codelab  regenerate docs/codelab/index.html (needs: pip install markdown pygments)
#   make clean
.PHONY: test test-target test-platform test-bench test-web qnx replay codelab clean

test: test-target test-platform test-bench test-web
	@echo "== all host tests passed (host Linux; QNX target runs are in evidence/)"

test-target:
	$(MAKE) -C target TARGET=host test

test-platform:
	$(MAKE) -C host/devsim test

test-bench:
	cd host/bench && python3 -m unittest discover -s tests -q

test-web:
	node host/web/tests/model_test.js

qnx:
	$(MAKE) -C target TARGET=qnx ARCH=x86_64

replay:
	bash host/bench/repro.sh --replay evidence/runs/final-20261215T0741Z

codelab:
	python3 docs/codelab/build_site.py

clean:
	$(MAKE) -C target clean 2>/dev/null || rm -rf target/build
	$(MAKE) -C host/devsim clean 2>/dev/null || true

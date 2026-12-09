#!/bin/bash

tail -F /home/mohaa/.openmohaa/main/qconsole.log | rg -i -o '.+aimbot.+|} .+ says .+|.+KMNERF.+' --line-buffered | rg -v '127.0.0.1|filtered out' --line-buffered | xargs -r -d '\n' -I{} curl -fsS --data-binary "{}" https://ntfy.sh/feho-mohaa-monitoring

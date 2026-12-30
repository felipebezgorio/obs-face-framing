#!/bin/bash
# report.sh <title> <command...>: runs it and shows the end of its output on the run's page.
title=$1; shift
"$@" 2>&1 | tee /tmp/report.log
rc=${PIPESTATUS[0]}
text=$(grep -vE '^ *$' /tmp/report.log | tail -n 45 | cut -c1-220)
text=${text//'%'/%25}; text=${text//$'\r'/}; text=${text//$'\n'/%0A}
[ "$rc" = 0 ] && level=notice || level=error
echo "::$level title=$title (exit $rc)::$text"
exit "$rc"

#!/usr/bin/env bash
# Which kinds of files a push or a pull request changed, so that CI can
# leave out work they cannot affect. Used by .github/workflows/*.yml.
#
#   changed.sh NAME=PATTERN[!EXCEPT]...
#
# For each NAME, writes NAME=true to $GITHUB_OUTPUT (to the screen without
# it) when a changed file's path matches the extended regular expression
# PATTERN from its start and does not match EXCEPT, else NAME=false.
#
# A push compares the commit before it with the one it brought (the whole
# push, however many commits); a pull request compares its base with what
# merging it gives. When that cannot be known (a new branch, a force push,
# a run by hand or on a schedule, a commit that cannot be fetched), every
# NAME is true: the work is done, never wrongly left out.
#
# Reads EVENT (github.event_name), BEFORE (github.event.before), AFTER
# (github.sha), FORCED (github.event.forced) and BASE
# (github.event.pull_request.base.sha) from the environment.
set -u

have() { git cat-file -e "$1^{commit}" 2>/dev/null || git fetch -q --no-tags --depth=1 origin "$1" 2>/dev/null; }

from="" to="${AFTER:-}"
case "${EVENT:-}" in
push)
    if [ "${FORCED:-false}" != true ] && [ -n "${BEFORE:-}" ] && [ -n "${BEFORE//0/}" ]; then from=$BEFORE; fi
    ;;
pull_request)
    from=${BASE:-}
    ;;
esac

all=1
files=""
if [ -n "$from" ] && [ -n "$to" ] && have "$from" && have "$to"; then
    if files=$(git diff --no-renames --name-only "$from" "$to"); then all=0; fi
fi

if [ $all = 1 ]; then
    echo "What this ${EVENT:-run} changed cannot be told: everything is taken as changed."
else
    echo "Changed from ${from:0:7} to ${to:0:7}:"
    if [ -n "$files" ]; then printf '%s\n' "$files" | sed 's/^/  /'; else echo "  nothing"; fi
fi

out=${GITHUB_OUTPUT:-/dev/stdout}
for arg in "$@"; do
    name=${arg%%=*}
    pat=${arg#*=}
    keep=${pat%%!*}
    except=""
    [ "$keep" != "$pat" ] && except=${pat#*!}
    v=false
    if [ $all = 1 ]; then
        v=true
    else
        hit=$(printf '%s\n' "$files" | grep -E "^($keep)" || true)
        if [ -n "$except" ]; then hit=$(printf '%s\n' "$hit" | grep -Ev "^($except)" || true); fi
        [ -n "$hit" ] && v=true
    fi
    echo "$name=$v" >> "$out"
    echo "$name: $v"
done

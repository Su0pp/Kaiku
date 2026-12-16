#!/bin/sh
# Runs every tst_ui test function in a process of its own. One long run of all of them is not reliable with Qt 6.4's
# offscreen software renderer (it can die with a signal after many windows), and a fresh process keeps one test's
# leftovers out of the next. A few tests build on the one before them: those run together with it (see "after").
# A run that dies with a signal is repeated (up to three times); a test that really fails counts as failed.
# Exits non-zero when anything failed.
bin="$1"
failed=""
count=0

# test -> the test it needs to have run first, in the same process
after() {
    case "$1" in
        stats_clicksStartSongsAndOpenPages) echo stats_pageCardsAndViewAllLists ;;
        smart_makeEditAndDeleteYourOwn) echo smart_cardsListThemAndOpen ;;
    esac
}

for fn in $("$bin" -functions 2>/dev/null | sed 's/().*//'); do
    count=$((count + 1))
    run="$(after "$fn") $fn"
    try=1
    while :; do
        # shellcheck disable=SC2086
        out=$("$bin" $run 2>&1)
        status=$?
        if [ "$status" -le 128 ] || [ "$try" -ge 3 ]; then break; fi
        echo "$fn died with signal $((status - 128)); running it again" >&2
        try=$((try + 1))
    done
    if [ "$status" -eq 0 ]; then
        echo "PASS  $fn"
    else
        failed="$failed $fn"
        echo "FAIL  $fn (exit $status)"
        echo "$out" | grep -E "^FAIL!|Loc:|Actual|Expected" | head -20
    fi
done

if [ -n "$failed" ]; then
    echo "FAILED:$failed" >&2
    exit 1
fi
echo "all $count tests passed"

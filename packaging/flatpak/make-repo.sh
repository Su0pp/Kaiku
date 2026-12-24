#!/usr/bin/env bash
# Turns Flatpak bundles into a small web site with a Flatpak repository, so that `flatpak update` finds new versions.
#
#   packaging/flatpak/make-repo.sh SITE_DIR SITE_URL BRANCH=BUNDLE [BRANCH=BUNDLE ...]
#   e.g.  make-repo.sh site https://su0pp.github.io/Kaiku nightly=kaiku-nightly.flatpak stable=kaiku-v1.0.0.flatpak
#
# The site has repo/ (the repository), kaiku-BRANCH.flatpakref (what `flatpak install` takes) and a start page. Only
# the newest version of each branch is kept; an update still only downloads the files that changed.
set -euo pipefail

app=io.github.su0pp.Kaiku
site=$1 url=${2%/}
shift 2
rm -rf "$site"
mkdir -p "$site"
repo=$site/repo
ostree init --repo="$repo" --mode=archive-z2

links=
for pair in "$@"; do
    branch=${pair%%=*} bundle=${pair#*=}
    want=app/$app/x86_64/$branch
    # imported on its own first, to see which branch it was built for
    tmp=$(mktemp -d)
    ostree init --repo="$tmp" --mode=archive-z2
    flatpak build-import-bundle --no-update-summary "$tmp" "$bundle"
    have=$(ostree refs --repo="$tmp" | grep "^app/$app/")
    if [ "$have" = "$want" ]; then
        ostree pull-local --repo="$repo" "$tmp" "$have"
    else # the branch is part of a version, so one built under another name has to be made again under this one
        flatpak build-commit-from --no-update-summary --src-repo="$tmp" --src-ref="$have" "$repo" "$want"
    fi
    rm -rf "$tmp"

    cat > "$site/kaiku-$branch.flatpakref" <<EOF
[Flatpak Ref]
Title=Kaiku
Name=$app
Branch=$branch
Url=$url/repo/
SuggestRemoteName=kaiku
RuntimeRepo=https://dl.flathub.org/repo/flathub.flatpakrepo
IsRuntime=false
EOF
    links+="<h2>$branch</h2><pre>flatpak install --user $url/kaiku-$branch.flatpakref</pre>"
done
flatpak build-update-repo --title=Kaiku "$repo"
rm -rf "$repo/tmp" "$repo/.lock"

cat > "$site/index.html" <<EOF
<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width">
<title>Kaiku Flatpak repository</title>
<style>
  body { background: #1a1b26; color: #c0caf5; font: 16px/1.5 system-ui, sans-serif; max-width: 46rem; margin: 3rem auto; padding: 0 1rem }
  a { color: #7aa2f7 }
  pre { background: #24283b; padding: 1rem; border-radius: 12px; overflow-x: auto }
</style>
<h1>Kaiku</h1>
<p>The Flatpak repository of <a href="https://github.com/Su0pp/Kaiku">Kaiku</a>. Installed from here,
<code>flatpak update</code> keeps it up to date.</p>
$links
</html>
EOF

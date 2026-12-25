#!/usr/bin/env bash

dir=/var/lib/github-ssh-keys
if [ "${1:-}" = -d ]; then
  dir=${2:?-d needs a directory}
  shift 2
fi

failed=0
mkdir -p "$dir/users"
chmod 755 "$dir" "$dir/users"

for user in "$@"; do
  if ! [[ $user =~ ^[A-Za-z0-9](-?[A-Za-z0-9])*$ ]]; then
    echo "skipping invalid user name '$user'" >&2
    failed=1
    continue
  fi
  tmp=$(mktemp "$dir/users/.$user.XXXXXX")
  code=$(curl -sS -L --retry 5 --retry-connrefused --max-time 60 \
    -o "$tmp" -w '%{http_code}' "https://github.com/$user.keys") || code=000
  case "$code" in
    200)
      awk -v user="$user" '/^(ssh-|ecdsa-|sk-)/ { print $1, $2, "github:" user }' "$tmp" >"$tmp.keys"
      chmod 644 "$tmp.keys"
      mv "$tmp.keys" "$dir/users/$user.keys"
      [ -s "$dir/users/$user.keys" ] || echo "$user has no SSH keys on GitHub" >&2
      ;;
    404)
      echo "GitHub has no user '$user'" >&2
      rm -f "$dir/users/$user.keys"
      failed=1
      ;;
    *)
      echo "fetching the keys of $user failed (HTTP $code), keeping the last copy" >&2
      failed=1
      ;;
  esac
  rm -f "$tmp"
done

out=$(mktemp "$dir/.root.XXXXXX")
for user in "$@"; do
  if [ -f "$dir/users/$user.keys" ]; then
    cat "$dir/users/$user.keys"
  fi
done >"$out"
chmod 644 "$out"
mv "$out" "$dir/root"

echo "$(wc -l <"$dir/root") keys of $# users in $dir/root"
exit "$failed"

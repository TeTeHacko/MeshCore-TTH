# Which releases to keep (pruning) and which to build OTA deltas from
# (pub-release.yml), shared so the two cannot drift: tth #36.
#
# Input: an array of Gitea releases (tag_name, created_at). Our releases only
# (tth-<sha8> or vX.Y.Z+tth.<date>[.n]), newest first.
#
#   keep($newest; $weeks): the newest $newest releases, plus the newest
#   release of every ISO week of the last $weeks weeks (an "anchor"). Anchors
#   form a weekly ladder: each one got deltas from the anchors before it, so a
#   node months behind still has a chain of deltas to today (the auto-OTA
#   planner walks it). 4. 12. 2026 a mast two days behind had no way left with
#   only the newest 5 kept.

def ours: map(select(.tag_name | startswith("tth-") or test("[+]tth[.]")));

def week: .created_at[0:10] | strptime("%Y-%m-%d") | mktime | strftime("%G-W%V");

def keep($newest; $weeks):
  ours | sort_by(.created_at) | reverse
  | ((now - $weeks * 7 * 86400) | strftime("%Y-%m-%d")) as $cut
  | (.[:$newest]) as $new
  | ([.[] | select(.created_at[0:10] >= $cut)] | group_by(week) | map(max_by(.created_at))) as $anchors
  | ($new + $anchors) | unique_by(.tag_name) | sort_by(.created_at) | reverse;

def prune($newest; $weeks):
  (keep($newest; $weeks) | map(.tag_name)) as $k
  | ours | map(select(.tag_name as $t | $k | index($t) | not));

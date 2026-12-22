# CS2RockTheVote Commands

Every command can be typed in chat (`!cmd`) or run from the console as `mm_cmd`, the reload as `mm_rtv_reload`.

The server console always has full access. `mm_rtv`, `mm_nominate`, `mm_vote` and `mm_revote` act for a player, so the server console can't run them.

Arguments are `key=value` pairs like cs2kz's, and a command's one argument can be typed without its key:
`!nominate de_dust2` is `!nominate map=de_dust2`, `!extend 15` is `!extend time=15`.

## Permissions

**Permission check order:**

1. Group overrides (`admin_groups.cfg`).
2. Global overrides (`cfg/cs2admin/admin_overrides.cfg`).
3. Default flag (below).

**If mm-cs2admin is not loaded:**

- open commands stay open.
- any command with a configured flag is restricted to the server console.

## Commands

| Chat                 | Console         | Default flag                   | Description                                            |
| -------------------- | --------------- | ------------------------------ | ------------------------------------------------------ |
| `!rtv`               | `mm_rtv`        | open                           | Rock the vote for a map change                         |
| `!nominate`, `!nom`  | `mm_nominate`   | `Permissions.Nominate`         | Nominate a map                                         |
| -                    | -               | `Permissions.NominateExternal` | `nominate_ext`: nominating off-list / workshop-ID maps |
| `!maps`, `!listmaps` | `mm_maps`       | open                           | List available maps in your console                    |
| `!reloadmaps`        | `mm_reloadmaps` | `Permissions.Admin`            | Admin: reload the map list                             |
| `!vote`              | `mm_vote`       | open                           | Open the ballot of an active vote                      |
| `!revote`            | `mm_revote`     | open                           | Change your vote in an active vote                     |
| `!extend [minutes]`  | `mm_extend`     | `Permissions.Extend`           | Admin: add time to the current map (config default)    |
| `!reloadrtv`         | `mm_rtv_reload` | `Permissions.Admin`            | Admin: reload cs2rtv config                            |

`mm_rtv_version` prints the plugin version and `mm_rtv_status` prints the plugin's state, from the server console only.

mm-cs2admin leaves its `!maps` to this plugin while both are loaded. Its `!map` changes maps from this plugin's map list.

Config permissions in `cfg/cs2rtv/core.cfg` accept a flag letter (`b`), a named flag (`generic`, `changemap`, `root`, ...), or empty for open.

That value becomes the command's default flag; an `admin_overrides.cfg` entry overrides it.

Override keys are the chat names without `!`. `nom` uses `nominate`, `listmaps` uses `maps`. The command group is `@cs2rtv`.

## admin_overrides.cfg examples

```json
"Overrides"
{
    "rtv"         "b"     // require generic admin to rock the vote
    "reloadmaps"  "g"     // require map-change flag
    "nominate"    "b"     // gate nominations to admins
    "@cs2rtv"     "b"     // gate every cs2rtv command at the group level
}
```

## Flag reference

- `a` reservation
- `b` generic
- `c` kick
- `d` ban
- `e` unban
- `f` slay
- `g` changemap
- `h` convars
- `i` config
- `j` chat
- `k` vote
- `l` password
- `m` rcon
- `n` cheats
- `o`-`t` custom 1–6
- `z` root (all access)

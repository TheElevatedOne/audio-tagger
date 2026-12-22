# bash completion for atagctl
_atagctl() {
    local cur prev cmd i
    cur=${COMP_WORDS[COMP_CWORD]}
    prev=${COMP_WORDS[COMP_CWORD-1]}
    local commands="show get filter functions set remove-tag tag-tag from-filename textfile number action actions
        cover rename rename-ff export templates playlist replaygain search apply demo help"
    local global="-n --dry-run --no-recurse --id3v2.4 --id3v1 --keep-time --windows-safe --version -h --help"
    for ((i = 1; i < COMP_CWORD; i++)); do
        case ${COMP_WORDS[i]} in
            -*) ;;
            *) cmd=${COMP_WORDS[i]}; break ;;
        esac
    done
    case $prev in
        --id3v1) COMPREPLY=($(compgen -W "keep write remove" -- "$cur")); return ;;
        --group) COMPREPLY=($(compgen -W "folder tag all none" -- "$cur")); return ;;
        --clip) COMPREPLY=($(compgen -W "n p a" -- "$cur")); return ;;
        --opus-mode) COMPREPLY=($(compgen -W "d r s t a" -- "$cur")); return ;;
        --source) COMPREPLY=($(compgen -W "musicbrainz discogs" -- "$cur")); return ;;
        --types) COMPREPLY=($(compgen -W "ID3v1 ID3v2 APE" -- "$cur")); return ;;
        -f|--format|--target|--max-peak|--start|--type|--old|--new|--artist|--album) return ;;
    esac
    if [[ -z $cmd ]]; then
        COMPREPLY=($(compgen -W "$commands $global" -- "$cur"))
        return
    fi
    if [[ $cur == -* ]]; then
        local opts=$global
        case $cmd in
            get|tag-tag|from-filename|textfile|rename) opts+=" -f --format" ;;
            remove-tag) opts+=" --types" ;;
            number) opts+=" --start --zeros --total --continuous --disc" ;;
            cover) opts+=" --type --replace -o --output" ;;
            rename-ff) opts+=" --old --new" ;;
            export|playlist) opts+=" -o --output" ;;
            replaygain) opts+=" --group --target --clip --max-peak --true-peak --skip-existing --lowercase --opus-mode --remove" ;;
            search) opts+=" --source --artist --album" ;;
            apply) opts+=" --source --cover --zeros" ;;
        esac
        COMPREPLY=($(compgen -W "$opts" -- "$cur"))
        return
    fi
    if [[ $cmd == cover && $prev == cover ]]; then
        COMPREPLY=($(compgen -W "add extract remove" -- "$cur"))
        return
    fi
    compopt -o filenames 2>/dev/null
    COMPREPLY=($(compgen -f -- "$cur"))
}
complete -F _atagctl atagctl

# fish completion for audio-tagger
complete -c audio-tagger -l demo -d 'Open a generated folder of demo files'
complete -c audio-tagger -l screenshot -r -a '(__fish_complete_directories)' -d 'Render every window to a folder'
complete -c audio-tagger -l self-test -r -a '(__fish_complete_directories)' -d 'Click through the GUI on generated files'
complete -c audio-tagger -l version -d 'Print the version'
complete -c audio-tagger -l help -d 'Show the usage'

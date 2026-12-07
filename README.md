# Snapping Turtle

Snapping Turtle is a UCI-compatible chess engine written in C++. It is designed around an aggressive playing style, with an emphasis on tactical play, attacking opportunities, and material sacrifices.

## Features

- UCI protocol support
- Custom position evaluation
- Aggressive move selection
- Position memory
- Time management

## Search

Snapping Turtle uses a chess search framework with additional logic to influence move selection. Its aggressive configuration can favour attacking moves and sacrifices over conventional engine preferences when the resulting position remains sufficiently favourable.

## Performance

In 10-minute rapid testing, Snapping Turtle has achieved average search depths of approximately 29–32 plies per move, depending on the position and hardware.

## Installation

1. Download the latest release.
2. Extract the files.
3. Open a UCI-compatible chess GUI.
4. Add Snapping Turtle as an external engine.
5. Select `snapping-turtle-aggressive.exe`.

## Online Play

Play against Snapping Turtle on Lichess:

https://lichess.org/@/SnappingTurtleBot

## Development

Snapping Turtle is an actively developed project, with ongoing work on search performance, evaluation, opening preparation, and time management.

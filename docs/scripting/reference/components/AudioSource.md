# AudioSource

*A component of the engine.*

A sound that comes from where the entity is, or music that is the same everywhere. It plays at the start, or when the game's code says so. The camera hears it, or an AudioListener.

## Properties

| Property | What it is | Default | What it does |
|---|---|---|---|
| `sound` | Any asset | none | A .wav, .flac, .ogg or .mp3 file |
| `volume` | Number, at least 0 | 1 | 1: as in the file. 0: silent |
| `pitch` | Number, 0.0625 to 8 | 1 | 2: an octave higher, and twice as fast |
| `is_looping` (Looping) | Yes or no | no | From the beginning again after the end |
| `plays_at_start` (Plays At Start) | Yes or no | no | When the game starts, or when the entity is made. Without, the game's code starts it |
| `is_3d` (3D) | Yes or no | yes | It comes from where the entity is, and is quieter farther away. Without, it is the same everywhere, such as music |
| `falloff` | One of `natural`, `linear` | `natural` | Natural: half as loud at twice the distance. Linear: evenly quieter up to the maximal distance |
| `min_distance` | Number, at least 0 | 1 | In meters. Up to here it has its full volume |
| `max_distance` | Number, at least 0 | 50 | In meters. From here on it isn't heard. 0: it is never too far |
| `max_voices` | Whole number, 1 to 64 | 1 | How many of it can be heard at once if it is played again before it ends. 1: it begins again |
| `bus` | Name | empty | Mixer bus name (Master, Music, SFX, Voice, UI). Empty: Master |

## In code

Its number is `game->tree->audio_source`, and its struct is [`AUDIO_SOURCE_COMP`](../components-in-code.md#audio_source_comp). How to use them: [Sound](../../sound.md).

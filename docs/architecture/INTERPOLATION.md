# Interpolation design (approach B)

Keep the simulation at 30 Hz. Draw at the display rate by blending the state at tick *N* with the
state at tick *N+1*. Nothing in the game logic changes, so the tick-counted bugs of the public
attempts cannot appear. The cost is a layer the engine does not have.

This is the design the plan is built on; it is intentionally written before any code exists, so the
first implementation can be judged against it.

## The model

```
tick N ends        tick N+1 ends
     |                  |
     T0                 T1
     |---- frame ----|  <- drawing with alpha = (now - T0) / (T1 - T0), clamped to [0,1]
```

* `T0`, `T1` come from the loop's own clock (`0x13DC390`), so the blend follows the engine's pacing,
  not a second timer.
* `alpha` is 0 at the tick boundary and approaches 1 just before the next tick.
* At 60 Hz presentation with 30 Hz logic, every other frame is `alpha ≈ 0.5`.

Two ways to apply `alpha`:

1. **Transform blend (v1).** Keep the previous and current world matrix of every drawn node, blend
   them at draw time (`M = lerp(M0, M1, alpha)`), upload the blend instead of the current matrix.
   Simple, no changes to the simulation, works for rigid objects and the camera.
2. **Sub-tick animation (v2, optional).** If Q4 shows the animation evaluator can sample at an
   arbitrary time, evaluate the pose at `T0 + alpha × (T1 - T0)` and skip matrix blending for
   skinned meshes. Better quality (no matrix-lerp shrink), more invasive.

Start with (1). It is enough to prove the idea and to measure the gain.

## What to interpolate, in order

| Layer | Why first/last | Risk |
|---|---|---|
| Camera view matrix | One matrix, obvious result, no skinning | Camera cuts (teleports) must snap, not blend |
| Actor root transforms | Henry and enemies are what the eye follows | Root motion already moves the mesh; blending must not fight it |
| Bone matrices | Limbs look stepped at 30 Hz | Matrix lerp shrinks joints; use quaternion nlerp if the format allows |
| Particles/effects | Small, fast, often dt-scaled already | Cheap to leave at 30 Hz in v1 |
| UI/HUD | Should not move between ticks | Draw unmodified, always |

Cutscenes are a policy decision, not a technical one: either force 30 Hz presentation during them
(easiest, and they were authored for 30) or keep interpolating with the camera-cut exception.

## Data structures

```
struct NodeState {
    void*  key;        // stable identity: node pointer, plus a generation counter if reused
    Mat4   prev;       // world matrix captured at tick N
    Mat4   curr;       // world matrix captured at tick N+1
    bool   valid;
};
```

* A hash map keyed by `(pointer, generation)`; a node that appears for the first time gets
  `prev = curr` so it does not fly in from the origin.
* Snapshot happens **once per tick**, at the end of the update, before the render. That is the only
  correct place: after the update, before anything reads the matrices.
* Blending happens in the draw path, keyed by the same pointer the draw call uses. If Q6 shows the
  drawn node is not the entity pointer, the key must be the drawn node.

## Blending

* Matrices: decompose to translation + rotation + scale, lerp translation and scale, nlerp/slerp
  rotation, recompose. Straight element-wise lerp is acceptable only as a throwaway test — it
  shrinks on large angles.
* Quaternions are better if the engine stores them; check before writing a matrix decomposer.
* Clamp `alpha` to `[0, 1]`. A missed tick must not push `alpha` past 1 (that is extrapolation and
  it jitters).

## Failure modes to design for

* **Camera cuts / teleports:** if the distance between `prev` and `curr` exceeds a threshold, snap.
  Same for an actor that respawns.
* **Load screens and room transitions:** the state is rebuilt; flush the map on the same event that
  clears the scene.
* **Pause/menu:** the tick stops; `alpha` must freeze at its last value, not keep growing.
* **Double-buffered objects:** if the engine swaps buffers, a pointer may mean a different object
  next tick. The generation counter exists for this; if it cannot be derived, key on the entity
  slot index instead and accept the risk.
* **First-person segments:** the camera is attached to the player; blending both root and camera
  can double the motion. Interpolate the camera and skip the attached actor.

## Performance

The blend is per drawn node per frame. With a few hundred nodes it is negligible; the map lookup and
matrix decomposition dominate. Cache the decomposition if profiling shows it.

## How this maps to the plan

* Item `06` answers Q1–Q3 and writes the hook points into `docs/re/BINARY-MAP.md`.
* Item `07` implements camera-only interpolation with an ini toggle and an A/B test.
* Item `08` extends it to actor roots, then to bones if the result holds.

A camera-only build that visibly smooths the pan at 60 fps is the go/no-go signal for the whole
approach. If it cannot be done without artifacts, stop and reconsider.

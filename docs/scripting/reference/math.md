# Math

Functions for numbers, vectors, rotations and matrices.

```c
#include "math/ymath.h"
```

### Y_SEC_TO_US_MULTIPLIER

```c
#define Y_SEC_TO_US_MULTIPLIER (1000.0f * 1000.0f)
```

The multiplier to convert seconds to microseconds.

### Y_SEC_TO_MS_MULTIPLIER

```c
#define Y_SEC_TO_MS_MULTIPLIER 1000.0f
```

The multiplier to convert seconds to milliseconds.

### Y_MS_TO_SEC_MULTIPLIER

```c
#define Y_MS_TO_SEC_MULTIPLIER 0.001f
```

The multiplier to convert milliseconds to seconds.

### Y_INFINITY

```c
#define Y_INFINITY (1e30f * 1e30f)
```

A huge number that should be larger than any valid number used.

### Y_FLOAT_EPSILON

```c
#define Y_FLOAT_EPSILON 1.192092896e-07f
```

Smallest positive number where 1.0 + `FLOAT_EPSILON` != 0

## General math functions

### ysin

```c
f32 ysin(f32 x);
```

### ycos

```c
f32 ycos(f32 x);
```

### ytan

```c
f32 ytan(f32 x);
```

### yacos

```c
f32 yacos(f32 x);
```

### yatan2

```c
f32 yatan2(f32 y, f32 x);
```

### ysqrt

```c
f32 ysqrt(f32 x);
```

### ylog2

```c
f32 ylog2(f32 x);
```

### ypow

```c
f32 ypow(f32 base, f32 exponent);
```

### yabs

```c
f32 yabs(f32 x);
```

### is_power_of_2

```c
b8 is_power_of_2(u64 value);
```

Indicates if the value is a power of 2. 0 is considered `_not_` a power of 2.

- `value`: The value to be interpreted.

**Returns:** True if a power of 2, otherwise false.

### yrandom

```c
i32 yrandom(void);
```

### yrandom_in_range

```c
i32 yrandom_in_range(i32 min, i32 max);
```

### fyrandom

```c
f32 fyrandom(void);
```

### fyrandom_in_range

```c
f32 fyrandom_in_range(f32 min, f32 max);
```

## Vector 2

### Vector2_create

```c
Vector2 Vector2_create(f32 x, f32 y);
```

Creates and returns a new 2-element vector using the supplied values.

- `x`: The x value.
- `y`: The y value.

**Returns:** A new 2-element vector.

### Vector2_zero

```c
Vector2 Vector2_zero(void);
```

Creates and returns a 2-component vector with all components set to 0.0f.

### Vector2_one

```c
Vector2 Vector2_one(void);
```

Creates and returns a 2-component vector with all components set to 1.0f.

### Vector2_up

```c
Vector2 Vector2_up(void);
```

Creates and returns a 2-component vector pointing up (0, 1).

### Vector2_down

```c
Vector2 Vector2_down(void);
```

Creates and returns a 2-component vector pointing down (0, -1).

### Vector2_left

```c
Vector2 Vector2_left(void);
```

Creates and returns a 2-component vector pointing left (-1, 0).

### Vector2_right

```c
Vector2 Vector2_right(void);
```

Creates and returns a 2-component vector pointing right (1, 0).

### Vector2_add

```c
Vector2 Vector2_add(Vector2 vector_0, Vector2 vector_1);
```

Adds `vector_1` to `vector_0` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector2_sub

```c
Vector2 Vector2_sub(Vector2 vector_0, Vector2 vector_1);
```

Subtracts `vector_1` from `vector_0` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector2_multiply

```c
Vector2 Vector2_multiply(Vector2 vector_0, Vector2 vector_1);
```

Multiplies `vector_0` by `vector_1` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector2_div

```c
Vector2 Vector2_div(Vector2 vector_0, Vector2 vector_1);
```

Divides `vector_0` by `vector_1` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector2_length_squared

```c
f32 Vector2_length_squared(Vector2 vector);
```

Returns the squared length of the provided vector.

- `vector`: The vector to retrieve the squared length of.

**Returns:** The squared length.

### Vector2_length

```c
f32 Vector2_length(Vector2 vector);
```

Returns the length of the provided vector.

- `vector`: The vector to retrieve the length of.

**Returns:** The length.

### Vector2_normalize

```c
void Vector2_normalize(Vector2* vector);
```

Normalizes the provided vector in place to a unit vector.

- `vector`: A pointer to the vector to be normalized.

### Vector2_normalized

```c
Vector2 Vector2_normalized(Vector2 vector);
```

Returns a normalized copy of the supplied vector.

- `vector`: The vector to be normalized.

**Returns:** A normalized copy of the supplied vector

### Vector2_compare

```c
b8 Vector2_compare(Vector2 vector_0, Vector2 vector_1, f32 tolerance);
```

Compares all elements of `vector_0` and `vector_1` and ensures the difference is less than tolerance.

- `vector_0`: The first vector.
- `vector_1`: The second vector.
- `tolerance`: The difference tolerance. Typically [`Y_FLOAT_EPSILON`](#y_float_epsilon) or similar.

**Returns:** True if within tolerance; otherwise false.

### Vector2_distance

```c
f32 Vector2_distance(Vector2 vector_0, Vector2 vector_1);
```

Returns the distance between `vector_0` and `vector_1`.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The distance between `vector_0` and `vector_1`.

## Vector 3

### Vector3_create

```c
Vector3 Vector3_create(f32 x, f32 y, f32 z);
```

Creates and returns a new 3-element vector using the supplied values.

- `x`: The x value.
- `y`: The y value.
- `z`: The z value.

**Returns:** A new 3-element vector.

### Vector3_from_Vector4

```c
Vector3 Vector3_from_Vector4(Vector4 vector);
```

Returns a new [`Vector3`](math-types.md#vector3) containing the x, y and z components of the supplied [`Vector4`](math-types.md#vector4), essentially dropping the w component.

- `vector`: The 4-component vector to extract from.

**Returns:** A new [`Vector3`](math-types.md#vector3)

### Vector3_to_Vector4

```c
Vector4 Vector3_to_Vector4(Vector3 vector, f32 w);
```

Returns a new [`Vector4`](math-types.md#vector4) using vector as the x, y and z components and w for w.

- `vector`: The 3-component vector.
- `w`: The w component.

**Returns:** A new [`Vector4`](math-types.md#vector4)

### Vector3_zero

```c
Vector3 Vector3_zero(void);
```

Creates and returns a 3-component vector with all components set to 0.0f.

### Vector3_one

```c
Vector3 Vector3_one(void);
```

Creates and returns a 3-component vector with all components set to 1.0f.

### Vector3_up

```c
Vector3 Vector3_up(void);
```

Creates and returns a 3-component vector pointing up (0, 1, 0).

### Vector3_down

```c
Vector3 Vector3_down(void);
```

Creates and returns a 3-component vector pointing down (0, -1, 0).

### Vector3_left

```c
Vector3 Vector3_left(void);
```

Creates and returns a 3-component vector pointing left (-1, 0, 0).

### Vector3_right

```c
Vector3 Vector3_right(void);
```

Creates and returns a 3-component vector pointing right (1, 0, 0).

### Vector3_forward

```c
Vector3 Vector3_forward(void);
```

Creates and returns a 3-component vector pointing forward (0, 0, -1).

### Vector3_back

```c
Vector3 Vector3_back(void);
```

Creates and returns a 3-component vector pointing backward (0, 0, 1).

### Vector3_add

```c
Vector3 Vector3_add(Vector3 vector_0, Vector3 vector_1);
```

Adds `vector_1` to `vector_0` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector3_sub

```c
Vector3 Vector3_sub(Vector3 vector_0, Vector3 vector_1);
```

Subtracts `vector_1` from `vector_0` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector3_multiply

```c
Vector3 Vector3_multiply(Vector3 vector_0, Vector3 vector_1);
```

Multiplies `vector_0` by `vector_1` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector3_multiply_scalar

```c
Vector3 Vector3_multiply_scalar(Vector3 vector_0, f32 scalar);
```

Multiplies all elements of `vector_0` by scalar and returns a copy of the result.

- `vector_0`: The vector to be multiplied.
- `scalar`: The scalar value.

**Returns:** A copy of the resulting vector.

### Vector3_div

```c
Vector3 Vector3_div(Vector3 vector_0, Vector3 vector_1);
```

Divides `vector_0` by `vector_1` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector3_length_squared

```c
f32 Vector3_length_squared(Vector3 vector);
```

Returns the squared length of the provided vector.

- `vector`: The vector to retrieve the squared length of.

**Returns:** The squared length.

### Vector3_length

```c
f32 Vector3_length(Vector3 vector);
```

Returns the length of the provided vector.

- `vector`: The vector to retrieve the length of.

**Returns:** The length.

### Vector3_normalize

```c
void Vector3_normalize(Vector3* vector);
```

Normalizes the provided vector in place to a unit vector.

- `vector`: A pointer to the vector to be normalized.

### Vector3_normalized

```c
Vector3 Vector3_normalized(Vector3 vector);
```

Returns a normalized copy of the supplied vector.

- `vector`: The vector to be normalized.

**Returns:** A normalized copy of the supplied vector

### Vector3_dot

```c
f32 Vector3_dot(Vector3 vector_0, Vector3 vector_1);
```

Returns the dot product between the provided vectors. Typically used to calculate the difference in direction.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The dot product.

### Vector3_cross

```c
Vector3 Vector3_cross(Vector3 vector_0, Vector3 vector_1);
```

Calculates and returns the cross product of the supplied vectors. The cross product is a new vector which is orthoganal to both provided vectors.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The cross product.

### Vector3_compare

```c
b8 Vector3_compare(Vector3 vector_0, Vector3 vector_1, f32 tolerance);
```

Compares all elements of `vector_0` and `vector_1` and ensures the difference is less than tolerance.

- `vector_0`: The first vector.
- `vector_1`: The second vector.
- `tolerance`: The difference tolerance. Typically [`Y_FLOAT_EPSILON`](#y_float_epsilon) or similar.

**Returns:** True if within tolerance; otherwise false.

### Vector3_distance

```c
f32 Vector3_distance(Vector3 vector_0, Vector3 vector_1);
```

Returns the distance between `vector_0` and `vector_1`.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The distance between `vector_0` and `vector_1`.

### Vector3_transform

```c
Vector3 Vector3_transform(Vector3 v, Matrice4 m);
```

Transform v by m. NOTE: It is assumed by this function that the vector v is a point, not a direction, and is calculated as if a w component with a value of 1.0f is there.

- `v`: The vector to transform.
- `m`: The matrix to transform by.

**Returns:** A transformed copy of v.

## Vector 4

### Vector4_create

```c
Vector4 Vector4_create(f32 x, f32 y, f32 z, f32 w);
```

Creates and returns a new 4-element vector using the supplied values.

- `x`: The x value.
- `y`: The y value.
- `z`: The z value.
- `w`: The w value.

**Returns:** A new 4-element vector.

### Vector4_to_Vector3

```c
Vector3 Vector4_to_Vector3(Vector4 vector);
```

Returns a new [`Vector3`](math-types.md#vector3) containing the x, y and z components of the supplied [`Vector4`](math-types.md#vector4), essentially dropping the w component.

- `vector`: The 4-component vector to extract from.

**Returns:** A new [`Vector3`](math-types.md#vector3)

### Vector4_from_Vector3

```c
Vector4 Vector4_from_Vector3(Vector3 vector, f32 w);
```

Returns a new [`Vector4`](math-types.md#vector4) using vector as the x, y and z components and w for w.

- `vector`: The 3-component vector.
- `w`: The w component.

**Returns:** A new [`Vector4`](math-types.md#vector4)

### Vector4_zero

```c
Vector4 Vector4_zero(void);
```

Creates and returns a 4-component vector with all components set to 0.0f.

### Vector4_one

```c
Vector4 Vector4_one(void);
```

Creates and returns a 4-component vector with all components set to 1.0f.

### Vector4_add

```c
Vector4 Vector4_add(Vector4 vector_0, Vector4 vector_1);
```

Adds `vector_1` to `vector_0` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector4_sub

```c
Vector4 Vector4_sub(Vector4 vector_0, Vector4 vector_1);
```

Subtracts `vector_1` from `vector_0` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector4_multiply

```c
Vector4 Vector4_multiply(Vector4 vector_0, Vector4 vector_1);
```

Multiplies `vector_0` by `vector_1` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector4_div

```c
Vector4 Vector4_div(Vector4 vector_0, Vector4 vector_1);
```

Divides `vector_0` by `vector_1` and returns a copy of the result.

- `vector_0`: The first vector.
- `vector_1`: The second vector.

**Returns:** The resulting vector.

### Vector4_length_squared

```c
f32 Vector4_length_squared(Vector4 vector);
```

Returns the squared length of the provided vector.

- `vector`: The vector to retrieve the squared length of.

**Returns:** The squared length.

### Vector4_length

```c
f32 Vector4_length(Vector4 vector);
```

Returns the length of the provided vector.

- `vector`: The vector to retrieve the length of.

**Returns:** The length.

### Vector4_normalize

```c
void Vector4_normalize(Vector4* vector);
```

Normalizes the provided vector in place to a unit vector.

- `vector`: A pointer to the vector to be normalized.

### Vector4_normalized

```c
Vector4 Vector4_normalized(Vector4 vector);
```

Returns a normalized copy of the supplied vector.

- `vector`: The vector to be normalized.

**Returns:** A normalized copy of the supplied vector

### Vector4_dot_f32

```c
f32 Vector4_dot_f32(
    f32 a0, f32 a1, f32 a2, f32 a3,
    f32 b0, f32 b1, f32 b2, f32 b3);
```

### Vector4_compare

```c
b8 Vector4_compare(Vector4 vector_0, Vector4 vector_1, f32 tolerance);
```

Compares all elements of `vector_0` and `vector_1` and ensures the difference is less than tolerance.

- `vector_0`: The first vector.
- `vector_1`: The second vector.
- `tolerance`: The difference tolerance. Typically `K_FLOAT_EPSILON` or similar.

**Returns:** True if within tolerance; otherwise false.

### Matrice4_identity

```c
Matrice4 Matrice4_identity(void);
```

Creates and returns an identity matrix:

{ {1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1} }

**Returns:** A new identity matrix

### Matrice4_multiply

```c
Matrice4 Matrice4_multiply(Matrice4 matrix_0, Matrice4 matrix_1);
```

Returns the result of multiplying `matrix_0` and `matrix_1`.

- `matrix_0`: The first matrix to be multiplied.
- `matrix_1`: The second matrix to be multiplied.

**Returns:** The result of the matrix multiplication.

### Matrice4_orthographic

```c
Matrice4 Matrice4_orthographic(f32 left, f32 right, f32 bottom, f32 top, f32 near_clip, f32 far_clip);
```

Creates and returns an orthographic projection matrix. Typically used to render flat or 2D scenes.

- `left`: The left side of the view Frustum.
- `right`: The right side of the view Frustum.
- `bottom`: The bottom side of the view Frustum.
- `top`: The top side of the view Frustum.
- `near_clip`: The near clipping plane distance.
- `far_clip`: The far clipping plane distance.

**Returns:** A new orthographic projection matrix.

### Matrice4_perspective

```c
Matrice4 Matrice4_perspective(f32 fov_radians, f32 aspect_ratio, f32 near_clip, f32 far_clip);
```

Creates and returns a perspective matrix. Typically used to render 3d scenes.

- `fov_radians`: The field of view in radians.
- `aspect_ratio`: The aspect ratio.
- `near_clip`: The near clipping plane distance.
- `far_clip`: The far clipping plane distance.

**Returns:** A new perspective matrix.

### Matrice4_look_at

```c
Matrice4 Matrice4_look_at(Vector3 position, Vector3 target, Vector3 up);
```

Creates and returns a look-at matrix, or a matrix looking at target from the perspective of position.

- `position`: The position of the matrix.
- `target`: The position to "look at".
- `up`: The up vector.

**Returns:** A matrix looking at target from the perspective of position.

### Matrice4_transposed

```c
Matrice4 Matrice4_transposed(Matrice4 matrix);
```

Returns a transposed copy of the provided matrix (`rows->colums`)

- `matrix`: The matrix to be transposed.

**Returns:** A transposed copy of of the provided matrix.

### Matrice4_inverse

```c
Matrice4 Matrice4_inverse(Matrice4 matrix);
```

Creates and returns an inverse of the provided matrix.

- `matrix`: The matrix to be inverted.

**Returns:** A inverted copy of the provided matrix.

### Matrice4_translation

```c
Matrice4 Matrice4_translation(Vector3 position);
```

### Matrice4_scale

```c
Matrice4 Matrice4_scale(Vector3 scale);
```

Returns a scale matrix using the provided scale.

- `scale`: The 3-component scale.

**Returns:** A scale matrix.

### Matrice4_euler_x

```c
Matrice4 Matrice4_euler_x(f32 angle_radians);
```

### Matrice4_euler_y

```c
Matrice4 Matrice4_euler_y(f32 angle_radians);
```

### Matrice4_euler_z

```c
Matrice4 Matrice4_euler_z(f32 angle_radians);
```

### Matrice4_euler_xyz

```c
Matrice4 Matrice4_euler_xyz(f32 x_radians, f32 y_radians, f32 z_radians);
```

### Matrice4_forward

```c
Vector3 Matrice4_forward(Matrice4 matrix);
```

Returns a forward vector relative to the provided matrix.

- `matrix`: The matrix from which to base the vector.

**Returns:** A 3-component directional vector.

### Matrice4_backward

```c
Vector3 Matrice4_backward(Matrice4 matrix);
```

Returns a backward vector relative to the provided matrix.

- `matrix`: The matrix from which to base the vector.

**Returns:** A 3-component directional vector.

### Matrice4_up

```c
Vector3 Matrice4_up(Matrice4 matrix);
```

Returns a upward vector relative to the provided matrix.

- `matrix`: The matrix from which to base the vector.

**Returns:** A 3-component directional vector.

### Matrice4_down

```c
Vector3 Matrice4_down(Matrice4 matrix);
```

Returns a downward vector relative to the provided matrix.

- `matrix`: The matrix from which to base the vector.

**Returns:** A 3-component directional vector.

### Matrice4_left

```c
Vector3 Matrice4_left(Matrice4 matrix);
```

Returns a left vector relative to the provided matrix.

- `matrix`: The matrix from which to base the vector.

**Returns:** A 3-component directional vector.

### Matrice4_right

```c
Vector3 Matrice4_right(Matrice4 matrix);
```

Returns a right vector relative to the provided matrix.

- `matrix`: The matrix from which to base the vector.

**Returns:** A 3-component directional vector.

### Matrice4_multiply_Vector3

```c
Vector3 Matrice4_multiply_Vector3(Matrice4 m, Vector3 v);
```

Performs m \* v

- `m`: The matrix to be multiplied.
- `v`: The vector to multiply by.

**Returns:** The transformed vector.

### Vector3_multiply_Matrice4

```c
Vector3 Vector3_multiply_Matrice4(Vector3 v, Matrice4 m);
```

Performs v \* m

- `v`: The vector to bemultiplied.
- `m`: The matrix to be multiply by.

**Returns:** The transformed vector.

### Matrice4_multiply_Vector4

```c
Vector4 Matrice4_multiply_Vector4(Matrice4 m, Vector4 v);
```

Performs m \* v

- `m`: The matrix to be multiplied.
- `v`: The vector to multiply by.

**Returns:** The transformed vector.

### Vector4_multiply_Matrice4

```c
Vector4 Vector4_multiply_Matrice4(Vector4 v, Matrice4 m);
```

Performs v \* m

- `v`: The vector to bemultiplied.
- `m`: The matrix to be multiply by.

**Returns:** The transformed vector.

## Quaternion

### Quaternion_identity

```c
Quaternion Quaternion_identity(void);
```

### Quaternion_normal

```c
f32 Quaternion_normal(Quaternion q);
```

### Quaternion_normalize

```c
Quaternion Quaternion_normalize(Quaternion q);
```

### Quaternion_conjugate

```c
Quaternion Quaternion_conjugate(Quaternion q);
```

### Quaternion_inverse

```c
Quaternion Quaternion_inverse(Quaternion q);
```

### Quaternion_multiply

```c
Quaternion Quaternion_multiply(Quaternion q_0, Quaternion q_1);
```

Turns by `q_1` first, then by `q_0`, as in glTF and Godot. For matrices it is the other way round: [`Matrice4_multiply(first, second)`](#matrice4_multiply).

### Quaternion_dot

```c
f32 Quaternion_dot(Quaternion q_0, Quaternion q_1);
```

### Quaternion_to_Matrice4

```c
Matrice4 Quaternion_to_Matrice4(Quaternion q);
```

Turns as in glTF and OpenXR: counterclockwise when the axis points at the viewer, as the `Matrice4_euler_*` functions do.

### Quaternion_from_direction

```c
Quaternion Quaternion_from_direction(Vector3 direction);
```

The shortest rotation that makes something looking along -Z look along the direction.

### Quaternion_to_rotation_matrix

```c
Matrice4 Quaternion_to_rotation_matrix(Quaternion q, Vector3 center);
```

Calculates a rotation matrix based on the Quaternionernion and the passed in center point.

### Quaternion_from_axis_angle

```c
Quaternion Quaternion_from_axis_angle(Vector3 axis, f32 angle, b8 normalize);
```

### Quaternion_slerp

```c
Quaternion Quaternion_slerp(Quaternion q_0, Quaternion q_1, f32 percentage);
```

### deg_to_rad

```c
f32 deg_to_rad(f32 degrees);
```

Converts provided degrees to radians.

- `degrees`: The degrees to be converted.

**Returns:** The amount in radians.

### rad_to_deg

```c
f32 rad_to_deg(f32 radians);
```

Converts provided radians to degrees.

- `radians`: The radians to be converted.

**Returns:** The amount in degrees.

### range_convert_f32

```c
f32 range_convert_f32(f32 value, f32 old_min, f32 old_max, f32 new_min, f32 new_max);
```

Converts value from the "old" range to the "new" range.

- `value`: The value to be converted.
- `from_min`: The minimum value from the old range.
- `from_max`: The maximum value from the old range.
- `to_min`: The minimum value from the new range.
- `to_max`: The maximum value from the new range.

**Returns:** The converted value.

### rgbu_to_u32

```c
void rgbu_to_u32(u32 r, u32 g, u32 b, u32* out_u32);
```

Converts rgb int values \[0-255\] to a single 32-bit integer.

- `r`: The red value \[0-255\].
- `g`: The green value \[0-255\].
- `b`: The blue value \[0-255\].
- `out_u32`: A pointer to hold the resulting integer.

### u32_to_rgb

```c
void u32_to_rgb(u32 rgbu, u32* out_r, u32* out_g, u32* out_b);
```

Converts the given 32-bit integer to rgb values \[0-255\].

- `rgbu`: The integer holding a rgb value.
- `out_r`: A pointer to hold the red value.
- `out_g`: A pointer to hold the green value.
- `out_b`: A pointer to hold the blue value.

### rgb_u32_to_Vector3

```c
void rgb_u32_to_Vector3(u32 r, u32 g, u32 b, Vector3* out_v);
```

Converts rgb integer values \[0-255\] to a [`Vector3`](math-types.md#vector3) of floating-point values \[0.0-1.0\]

- `r`: The red value \[0-255\].
- `g`: The green value \[0-255\].
- `b`: The blue value \[0-255\].
- `out_v`: A pointer to hold the vector of floating-point values.

### Vector3_to_rgb_u32

```c
void Vector3_to_rgb_u32(Vector3 v, u32* out_r, u32* out_g, u32* out_b);
```

Converts a [`Vector3`](math-types.md#vector3) of rgbvalues \[0.0-1.0\] to integer rgb values \[0-255\].

- `v`: The vector of rgb values \[0.0-1.0\] to be converted.
- `out_r`: A pointer to hold the red value.
- `out_g`: A pointer to hold the green value.
- `out_b`: A pointer to hold the blue value.

### plane_3d_create

```c
Plane3D plane_3d_create(Vector3 p1, Vector3 norm);
```

### frustum_create

```c
Frustum frustum_create(const Vector3* position, const Vector3* forward, const Vector3* right, const Vector3* up, f32 aspect, f32 fov, f32 near, f32 far);
```

Creates and returns a Frustum based on the provided position, direction vectors, aspect, field of view, and near/far clipping planes (typically obtained from a camera). This is typically used for Frustum culling.

- `position`: A constant pointer to the position to be used.
- `forward`: A constant pointer to the forward vector to be used.
- `right`: A constant pointer to the right vector to be used.
- `up`: A constant pointer to the up vector to be used.
- `aspect`: The aspect ratio.
- `fov`: The vertical field of view.
- `near`: The near clipping plane distance.
- `far`: The far clipping plane distance.

**Returns:** A shiny new Frustum.

### plane_signed_distance

```c
f32 plane_signed_distance(const Plane3D* p, const Vector3* position);
```

Obtains the signed distance between the plane p and the provided postion.

- `p`: A constant pointer to a plane.
- `position`: A constant pointer to a position.

**Returns:** The signed distance from the point to the plane.

### plane_intersects_sphere

```c
b8 plane_intersects_sphere(const Plane3D* p, const Vector3* center, f32 radius);
```

Indicates if plane p intersects a sphere constructed via center and radius.

- `p`: A constant pointer to a plane.
- `center`: A constant pointer to a position representing the center of a sphere.
- `radius`: The radius of the sphere.

**Returns:** True if the sphere intersects the plane; otherwise false.

### frustum_intersects_sphere

```c
b8 frustum_intersects_sphere(const Frustum* f, const Vector3* center, f32 radius);
```

Indicates if the Frustum intersects (or contains) a sphere constructed via center and radius.

- `f`: A constant pointer to a Frustum.
- `center`: A constant pointer to a position representing the center of a sphere.
- `radius`: The radius of the sphere.

**Returns:** True if the sphere is intersected by or contained within the Frustum f; otherwise false.

### plane_intersects_aabb

```c
b8 plane_intersects_aabb(const Plane3D* p, const Vector3* center, const Vector3* extents);
```

Indicates if plane p intersects an axis-aligned bounding box constructed via center and extents.

- `p`: A constant pointer to a plane.
- `center`: A constant pointer to a position representing the center of an axis-aligned bounding box.
- `extents`: The half-extents of an axis-aligned bounding box.

**Returns:** True if the axis-aligned bounding box intersects the plane; otherwise false.

### frustum_intersects_aabb

```c
b8 frustum_intersects_aabb(const Frustum* f, const Vector3* center, const Vector3* extents);
```

Indicates if Frustum f intersects an axis-aligned bounding box constructed via center and extents.

- `f`: A constant pointer to a Frustum.
- `center`: A constant pointer to a position representing the center of an axis-aligned bounding box.
- `extents`: The half-extents of an axis-aligned bounding box.

**Returns:** True if the axis-aligned bounding box is intersected by or contained within the Frustum f; otherwise false.

#pragma once

#include <cmath>
#include <concepts>
#include <type_traits>

#include <math/Mat.h>
#include <math/Quat.h>
#include <math/Vec.h>

//=============================================================================
// Transform3d<T>
//
// 3D translation, quaternion rotation, and scale for Sencha's column-vector math.
//
// Conventions:
//   - Local Forward is -Z, local Right is +X, and local Up is +Y.
//   - Points and vectors are transformed as Translation * Rotation * Scale.
//   - A * B means "apply B first, then A", matching Mat and Quat composition.
//   - ToMat4() emits a row-major Mat compatible with Mat * Vec.
//
// Note:
//   TRS values cannot exactly represent every composition of rotated
//   non-uniform scales because that can introduce shear. Transform composition
//   keeps explicit TRS components; use matrix multiplication for exact arbitrary
//   affine composition when shear matters.
//=============================================================================
template <typename T = float>
struct Transform3d
{
	static_assert(std::is_arithmetic_v<T>, "Transform3d component type must be arithmetic.");

	// -- Data ---------------------------------------------------------------

	Vec<3, T> Position = Vec<3, T>::Zero();
	Quat<T> Rotation = Quat<T>::Identity();
	Vec<3, T> Scale = Vec<3, T>::One();

	// -- Construction -------------------------------------------------------

	constexpr Transform3d() = default;

	constexpr Transform3d(const Vec<3, T>& position, const Quat<T>& rotation, const Vec<3, T>& scale)
		: Position(position), Rotation(rotation), Scale(scale)
	{
	}

	// -- Comparison ---------------------------------------------------------

	constexpr bool operator==(const Transform3d& other) const
	{
		return Position == other.Position
			&& Rotation == other.Rotation
			&& Scale == other.Scale;
	}

	bool NearlyEquals(const Transform3d& other, T epsilon = T{1e-6}) const
		requires std::floating_point<T>
	{
		return std::abs(Position.X - other.Position.X) <= epsilon
			&& std::abs(Position.Y - other.Position.Y) <= epsilon
			&& std::abs(Position.Z - other.Position.Z) <= epsilon
			&& Rotation.NearlyEquals(other.Rotation, epsilon)
			&& std::abs(Scale.X - other.Scale.X) <= epsilon
			&& std::abs(Scale.Y - other.Scale.Y) <= epsilon
			&& std::abs(Scale.Z - other.Scale.Z) <= epsilon;
	}

	// -- Transform operations ----------------------------------------------

	Vec<3, T> TransformPoint(const Vec<3, T>& point) const
		requires std::floating_point<T>
	{
		return Position + TransformVector(point);
	}

	Vec<3, T> TransformVector(const Vec<3, T>& vector) const
		requires std::floating_point<T>
	{
		return Rotation.RotateVector(ComponentScale(vector, Scale));
	}

	// Exact inverses of the pair above, for expressing a world-space value back
	// in this transform's frame -- the direction a hierarchy needs when a value
	// is authored in world space and stored relative to a parent. A zero scale
	// axis is not invertible, so it passes the component through rather than
	// dividing; the caller gets a finite answer instead of a NaN that spreads.
	Vec<3, T> InverseTransformVector(const Vec<3, T>& vector) const
		requires std::floating_point<T>
	{
		const Vec<3, T> unrotated = Rotation.Conjugate().RotateVector(vector);
		return Vec<3, T>{
			Scale.X != T{ 0 } ? unrotated.X / Scale.X : unrotated.X,
			Scale.Y != T{ 0 } ? unrotated.Y / Scale.Y : unrotated.Y,
			Scale.Z != T{ 0 } ? unrotated.Z / Scale.Z : unrotated.Z
		};
	}

	Vec<3, T> InverseTransformPoint(const Vec<3, T>& point) const
		requires std::floating_point<T>
	{
		return InverseTransformVector(point - Position);
	}

	Vec<3, T> Forward() const
		requires std::floating_point<T>
	{
		return Rotation.RotateVector(Vec<3, T>::Forward());
	}

	Vec<3, T> Right() const
		requires std::floating_point<T>
	{
		return Rotation.RotateVector(Vec<3, T>::Right());
	}

	Vec<3, T> Up() const
		requires std::floating_point<T>
	{
		return Rotation.RotateVector(Vec<3, T>::Up());
	}

	Mat<3, 3, T> ToMat3() const
		requires std::floating_point<T>
	{
		Mat<3, 3, T> rotation = Rotation.ToMat3();
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c)
				rotation.Data[r][c] *= Scale[c];
		return rotation;
	}

	Mat<4, 4, T> ToMat4() const
		requires std::floating_point<T>
	{
		Mat<3, 3, T> linear = ToMat3();
		Mat<4, 4, T> result = Mat<4, 4, T>::Identity();
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c)
				result.Data[r][c] = linear.Data[r][c];

		result.Data[0][3] = Position.X;
		result.Data[1][3] = Position.Y;
		result.Data[2][3] = Position.Z;
		return result;
	}

	// ToMat4's inverse. Exact for a matrix ToMat4 can make; a mirrored one
	// keeps its handedness in a negative X scale. Shear has no TRS form: the
	// translation stays exact and the rotation is the nearest normalized one.
	static Transform3d FromMat4(const Mat<4, 4, T>& matrix)
		requires std::floating_point<T>
	{
		Vec<3, T> axes[3];
		Vec<3, T> scale;
		for (int c = 0; c < 3; ++c)
		{
			axes[c] = Vec<3, T>(matrix.Data[0][c], matrix.Data[1][c], matrix.Data[2][c]);
			scale[c] = axes[c].Magnitude();
			if (scale[c] > T{0})
				axes[c] = axes[c] / scale[c];
		}
		if (axes[0].Cross(axes[1]).Dot(axes[2]) < T{0})
		{
			scale.X = -scale.X;
			axes[0] = axes[0] * T{-1};
		}
		return Transform3d{ Vec<3, T>(matrix.Data[0][3], matrix.Data[1][3], matrix.Data[2][3]),
		                    Quat<T>::FromBasis(axes[0], axes[1], axes[2]).Normalized(), scale };
	}

	Transform3d operator*(const Transform3d& other) const
		requires std::floating_point<T>
	{
		return Transform3d{
			TransformPoint(other.Position),
			Rotation * other.Rotation,
			ComponentScale(Scale, other.Scale)
		};
	}

	Transform3d& operator*=(const Transform3d& other)
		requires std::floating_point<T>
	{
		*this = *this * other;
		return *this;
	}

	// -- Static factories ---------------------------------------------------

	static constexpr Transform3d Identity()
	{
		return Transform3d{};
	}

	// Placed at `position`, unrotated and unscaled.
	static constexpr Transform3d Translation(const Vec<3, T>& position)
	{
		Transform3d transform{};
		transform.Position = position;
		return transform;
	}

	// Component-wise blend: linear for position and scale, shortest-path
	// spherical for rotation. Interpolating the TRS components rather than the
	// matrices is what keeps the result a well-formed transform.
	static Transform3d Interpolate(const Transform3d& from, const Transform3d& to, T t)
		requires std::floating_point<T>
	{
		return Transform3d{
			Vec<3, T>::Lerp(from.Position, to.Position, t),
			Quat<T>::Slerp(from.Rotation, to.Rotation, t),
			Vec<3, T>::Lerp(from.Scale, to.Scale, t),
		};
	}

private:
	static constexpr Vec<3, T> ComponentScale(const Vec<3, T>& a, const Vec<3, T>& b)
	{
		return Vec<3, T>(
			a.X * b.X,
			a.Y * b.Y,
			a.Z * b.Z
		);
	}
};

// -- Common aliases ---------------------------------------------------------

using Transform3f = Transform3d<float>;
using Transform3dd = Transform3d<double>;

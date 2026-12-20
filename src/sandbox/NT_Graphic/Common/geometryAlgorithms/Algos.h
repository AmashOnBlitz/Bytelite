// Special thanks to the legends out there
// Elmer Gilbert
// Daniel Johnson
// S. Sathiya Keerthi
// made this easy for me otherwise this was a hell 
// when I implemented it with overloading
#pragma once
#include "../../NTPreprocessor.h"
#include "../Types/Point.h"
#include "../Types/Line.h"
#include "../Types/Rect.h"
#include "../Types/RoundedRect.h"
#include "../Types/Circle.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <cstddef>

/*
IMP: All shapes here are convex, so every shape just needs to tell us
which point is the farthest in a given direction (Support).
Intersects() uses GJK on top of Support().
InBound() currently handles point containment. Generic shape containment
requires a more rigorous implementation than checking a finite number
of directions.
Adding a new convex shape (Ellipse, Triangle, etc.) should only require
adding its Support() overload for GJK intersection!
*/

namespace NT_GRAPHICS {
    struct Geometry {
        Geometry() = delete;

        static Point Support(
            const Point& point,
            const Point& direction
        ) {
            return point;
        }

        static Point Support(
            const Line& line,
            const Point& direction
        ) {
            if (Dot(direction, line.Start()) >= Dot(direction, line.End()))
                return line.Start();

            return line.End();
        }

        static Point Support(
            const Rect& rect,
            const Point& direction
        ) {
            return Point(
                direction.X() >= 0 ? rect.Right() : rect.Left(),
                direction.Y() >= 0 ? rect.Bottom() : rect.Top()
            );
        }

        static Point Support(
            const RoundedRect& rect,
            const Point& direction
        ) {
            const float rx = ClampedRadiusX(rect);
            const float ry = ClampedRadiusY(rect);

            const float cx = direction.X() >= 0
                ? rect.Right() - rx
                : rect.Left() + rx;

            const float cy = direction.Y() >= 0
                ? rect.Bottom() - ry
                : rect.Top() + ry;

            const float dx = direction.X();
            const float dy = direction.Y();

            const float denominator = std::sqrt(
                rx * rx * dx * dx +
                ry * ry * dy * dy
            );

            if (denominator == 0)
                return Point(cx, cy);

            return Point(
                cx + rx * rx * dx / denominator,
                cy + ry * ry * dy / denominator
            );
        }

        static Point Support(
            const Circle& circle,
            const Point& direction
        ) {
            const float length = std::sqrt(Dot(direction, direction));

            if (length == 0)
                return circle.Pos();

            return Point(
                circle.PosX() + circle.Radius() * direction.X() / length,
                circle.PosY() + circle.Radius() * direction.Y() / length
            );
        }

        template<typename A, typename B>
        static bool Intersects(
            const A& first,
            const B& second
        ) {
            constexpr double epsilon = 0.000001;

            std::array<Point, 3> simplex;
            size_t count = 1;

            simplex[0] = Minkowski(first, second, Point(1, 0));

            Point closest = simplex[0];

            for (int i = 0; i < MaxIterations; i++) {
                const double distanceSquared = Dot(closest, closest);

                if (distanceSquared <= epsilon * epsilon)
                    return true;

                const Point support = Minkowski(
                    first,
                    second,
                    Point(-closest.X(), -closest.Y())
                );

                const double progress =
                    distanceSquared - Dot(support, closest);

                if (progress <= epsilon * distanceSquared)
                    return false;

                simplex[count++] = support;

                if (!Reduce(simplex, count, closest))
                    return true;
            }

            return Dot(closest, closest) <= epsilon * epsilon;
        }

        static bool Intersects(
            const Line& first,
            const Line& second
        ) {
            return first.Intersects(second);
        }

        template<typename A>
        static bool InBound(
            const A& outer,
            const Point& point
        ) {
            return Intersects(outer, point);
        }

    private:
        static constexpr int MaxIterations = 64;

        static double Dot(
            const Point& a,
            const Point& b
        ) {
            return static_cast<double>(a.X()) * b.X() +
                static_cast<double>(a.Y()) * b.Y();
        }

        static float ClampedRadiusX(const RoundedRect& rect) {
            return std::clamp(
                rect.RadiusX(),
                0.0f,
                rect.Width() / 2.0f
            );
        }

        static float ClampedRadiusY(const RoundedRect& rect) {
            return std::clamp(
                rect.RadiusY(),
                0.0f,
                rect.Height() / 2.0f
            );
        }

        template<typename A, typename B>
        static Point Minkowski(
            const A& first,
            const B& second,
            const Point& direction
        ) {
            const Point a = Support(first, direction);

            const Point b = Support(
                second,
                Point(-direction.X(), -direction.Y())
            );

            return Point(
                a.X() - b.X(),
                a.Y() - b.Y()
            );
        }

        static Point ClosestOnSegment(
            const Point& a,
            const Point& b
        ) {
            const double dx = static_cast<double>(b.X()) - a.X();
            const double dy = static_cast<double>(b.Y()) - a.Y();

            const double lengthSquared = dx * dx + dy * dy;

            if (lengthSquared == 0)
                return a;

            const double t = std::clamp(
                -(static_cast<double>(a.X()) * dx +
                  static_cast<double>(a.Y()) * dy) / lengthSquared,
                0.0,
                1.0
            );

            return Point(
                static_cast<float>(a.X() + t * dx),
                static_cast<float>(a.Y() + t * dy)
            );
        }

        static double Side(
            const Point& a,
            const Point& b
        ) {
            return
                (static_cast<double>(b.X()) - a.X()) * (-a.Y()) -
                (static_cast<double>(b.Y()) - a.Y()) * (-a.X());
        }

        static bool Reduce(
            std::array<Point, 3>& simplex,
            size_t& count,
            Point& closest
        ) {
            if (count == 1) {
                closest = simplex[0];
                return true;
            }

            if (count == 2) {
                closest = ClosestOnSegment(
                    simplex[0],
                    simplex[1]
                );

                return true;
            }

            const Point a = simplex[0];
            const Point b = simplex[1];
            const Point c = simplex[2];

            const double abX = static_cast<double>(b.X()) - a.X();
            const double abY = static_cast<double>(b.Y()) - a.Y();

            const double acX = static_cast<double>(c.X()) - a.X();
            const double acY = static_cast<double>(c.Y()) - a.Y();

            const double bcX = static_cast<double>(c.X()) - b.X();
            const double bcY = static_cast<double>(c.Y()) - b.Y();

            const double area = abX * acY - abY * acX;

            const double maxEdgeSquared = std::max({
                abX * abX + abY * abY,
                acX * acX + acY * acY,
                bcX * bcX + bcY * bcY
                                                   });

            const double areaTolerance =
                1e-12 * std::max(1.0, maxEdgeSquared);

            if (std::abs(area) <= areaTolerance) {
                return ReduceToClosestEdge(simplex, count, closest);
            }

            const double s1 = Side(a, b);
            const double s2 = Side(b, c);
            const double s3 = Side(c, a);

            const double sideTolerance =
                1e-12 * std::max(1.0, maxEdgeSquared);

            const bool hasNegative =
                s1 < -sideTolerance ||
                s2 < -sideTolerance ||
                s3 < -sideTolerance;

            const bool hasPositive =
                s1 > sideTolerance ||
                s2 > sideTolerance ||
                s3 > sideTolerance;

            if (!(hasNegative && hasPositive)) {
                closest = Point(0, 0);
                return false;
            }

            return ReduceToClosestEdge(simplex, count, closest);
        }

        static bool ReduceToClosestEdge(
            std::array<Point, 3>& simplex,
            size_t& count,
            Point& closest
        ) {
            const Point a = simplex[0];
            const Point b = simplex[1];
            const Point c = simplex[2];

            size_t from = 0;
            size_t to = 1;

            closest = ClosestOnSegment(a, b);

            Point other = ClosestOnSegment(b, c);

            if (Dot(other, other) < Dot(closest, closest)) {
                closest = other;
                from = 1;
                to = 2;
            }

            other = ClosestOnSegment(c, a);

            if (Dot(other, other) < Dot(closest, closest)) {
                closest = other;
                from = 2;
                to = 0;
            }

            const Point first = simplex[from];
            const Point second = simplex[to];

            simplex[0] = first;
            simplex[1] = second;

            count = 2;

            return true;
        }
    };
}

"""The twenty-two footballers. Each always looks the same: the list below, and a face drawn from the player's own number."""
import numpy as np

# Colours of skin, hair and iris as light they reflect (linear).
TONES = {"pale": (0.55, 0.365, 0.28), "fair": (0.48, 0.30, 0.215), "tan": (0.40, 0.235, 0.155), "olive": (0.33, 0.19, 0.122),
         "bronze": (0.24, 0.13, 0.08), "brown": (0.155, 0.08, 0.048), "deep": (0.095, 0.048, 0.030), "ebony": (0.056, 0.030, 0.020)}
HAIRS = {"black": (0.020, 0.016, 0.014), "dark": (0.032, 0.020, 0.013), "brown": (0.05, 0.027, 0.014), "chestnut": (0.085, 0.038, 0.017),
         "light": (0.17, 0.10, 0.05), "blond": (0.34, 0.23, 0.115), "red": (0.20, 0.06, 0.02), "bleached": (0.60, 0.52, 0.36)}
IRISES = {"brown": (0.10, 0.045, 0.02), "hazel": (0.20, 0.12, 0.045), "blue": (0.17, 0.27, 0.40), "green": (0.17, 0.23, 0.12), "grey": (0.25, 0.28, 0.30)}


class Person:
    def __init__(self, number, tone, hair, style, iris, stubble=0.0, beard=0.0, reach=90.0, brow=0.9, recede=0.0, thicker=1.0,
                 tips=None, strong=0.8, lids=6.0, freckles=0.0):
        self.number, self.tone, self.hair, self.style, self.iris = number, TONES[tone], HAIRS[hair], style, IRISES[iris]
        self.stubble, self.beard, self.reach = stubble, beard, reach  # shadow of a beard, length of one in cm, degrees from the front it covers
        self.brow, self.recede, self.thicker = brow, recede, thicker
        self.tips = HAIRS[tips] if tips else self.hair
        self.strong, self.lids, self.freckles = strong, lids, freckles

    def shape(self, heads):
        """The head's points: a draw from the model of real faces, made a little more athletic."""
        rng = np.random.default_rng(100 + self.number)
        codes = heads.model.coherent(heads.model.random(rng, 1.15))
        return heads.droop(heads.model.shape(codes) + self.strong * heads.strong, self.lids)


PEOPLE = [
    # Coral FC, by squad place: Marlow, Duarte, Kessler, Adebayo, Vidal, Holm, Okoro, Fontaine, Brandt, Silva, Renner
    Person(0, "fair", "brown", "crew", "blue", stubble=0.55),
    Person(1, "olive", "black", "swept", "brown", stubble=0.5, beard=0.7),
    Person(2, "pale", "blond", "parted", "blue", brow=0.6),
    Person(3, "deep", "black", "buzz", "brown", stubble=0.4, beard=0.6, reach=34),
    Person(4, "tan", "dark", "crop", "hazel", stubble=0.5),
    Person(5, "pale", "light", "tied", "grey", stubble=0.5, beard=1.0, brow=0.75),
    Person(6, "ebony", "black", "twists", "brown"),
    Person(7, "brown", "black", "afro", "brown", stubble=0.4),
    Person(8, "fair", "red", "crew", "green", stubble=0.45, beard=0.55, brow=0.7, freckles=0.6),
    Person(9, "bronze", "black", "curls", "brown", stubble=0.35, tips="bleached"),
    Person(10, "fair", "brown", None, "hazel", stubble=0.6, beard=0.5, recede=1.2),
    # Sky United: Ashby, Moreno, Lindqvist, Osei, Calvo, Hartmann, Diallo, Price, Nakamura, Ferro, Quinn
    Person(11, "pale", "chestnut", "crop", "green", stubble=0.35),
    Person(12, "olive", "dark", "flowing", "brown", stubble=0.6),
    Person(13, "pale", "bleached", "swept", "blue", brow=0.45, tips="bleached"),
    Person(14, "deep", "black", None, "brown", stubble=0.5, beard=0.8),
    Person(15, "tan", "black", "buzz", "brown", stubble=0.8, recede=1.5),
    Person(16, "fair", "light", "parted", "hazel", stubble=0.4),
    Person(17, "ebony", "black", "crew", "brown", thicker=0.6),
    Person(18, "brown", "black", "curls", "brown", stubble=0.45, beard=0.45, reach=34),
    Person(19, "tan", "black", "crop", "brown", brow=0.8, lids=9.0, strong=0.5),
    Person(20, "olive", "dark", "swept", "hazel", stubble=0.6, beard=0.6),
    Person(21, "pale", "light", "curls", "blue", brow=0.6, freckles=0.8),
]
